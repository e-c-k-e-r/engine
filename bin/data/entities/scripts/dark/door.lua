local ent = ent
local scene = entities.currentScene()

local transform = ent:getComponent("Transform")
local physicsBody = ent:getComponent("PhysicsBody")
local metadata = ent:getComponent("Metadata")
local darkMeta = metadata["dark"] or {}
local doorMeta = darkMeta["door"] or {}
local classTags = doorMeta["class_tags"] or (darkMeta["class_tags"] or "")

local state = 0

local isRotating = doorMeta["is_rotating"] == true
local closedPos = tonumber(doorMeta["closed"]) or 0.0
local openPos = tonumber(doorMeta["open"]) or 90.0
local speed = tonumber(doorMeta["speed"]) or 2.0
local axisRaw = tonumber(doorMeta["axis"]) or 2

local localAxis = Vector3f(0, 1, 0)
if axisRaw == 0 then
	localAxis = Vector3f(1, 0, 0)
elseif axisRaw == 1 then
	localAxis = Vector3f(0, 0, 1)
end

local currentWav = ""
local currentSchemaName = ""

local moveAxis = transform.orientation:rotate( localAxis )

if isRotating then
	-- (the loader says degrees for where it is and radians a second for how fast it turns; a sliding door's are in metres already)
	closedPos = math.rad(closedPos)
	openPos = math.rad(openPos)
end

local targetDistance = math.abs(openPos - closedPos)
local currentDistance = 0.0

local status = tonumber(doorMeta["status"]) or 0
if status == 1 then
	state = 2
	currentDistance = targetDistance
end
local initialState, initialDistance = state, currentDistance

local polarity = (openPos > closedPos) and 1 or -1

local status = tonumber(doorMeta["status"]) or 0
local oldStateString = (status == 1) and "Open" or "Closed"

local function stopCurrentSound()
	if currentWav ~= "" then
		ent:callHook("sound:Stop.%UID%", { filename = currentWav })
		currentWav = ""
	end
end

local function playEnvSchema(newState)
	local queryTags = classTags
	if queryTags ~= "" then queryTags = queryTags .. ", " end
	queryTags = queryTags .. "Event StateChange, OpenState " .. newState .. ", OldOpenState " .. oldStateString

	local resolvedUrl, schemaName = _G.DarkUtils.playSound(ent, queryTags, nil, {
		spatial = true,
		volume = 1.0,
		rolloffFactor = 1.0,
		unique = true
	})

	if resolvedUrl then
		if (newState == "Open" or newState == "Closed") and schemaName == currentSchemaName then
			return
		end
		stopCurrentSound()
		currentSchemaName = schemaName
		currentWav = resolvedUrl
	end
end


local function setDoorState(newState)
	ent:wake() -- (the tick is asleep while the door is stopped)
	if newState == "Open" and (state == 0 or state == 3) then
		oldStateString = (state == 0) and "Closed" or "Closing"
		state = 1
		playEnvSchema("Opening")

	elseif newState == "Close" and (state == 2 or state == 1) then
		oldStateString = (state == 2) and "Open" or "Opening"
		state = 3
		playEnvSchema("Closing")
	end
end
-- tick
local atRest = false -- stopped (closed or open) with its velocity already zero: there is nothing to do until a message changes its state

local function finishOpening()
	state = 2
	ent:callHook("sound:Stop.%UID%", {})
	oldStateString = "Opening"
	playEnvSchema("Open")
end
local function finishClosing()
	state = 0
	ent:callHook("sound:Stop.%UID%", {})
	oldStateString = "Closing"
	playEnvSchema("Closed")
end

-- A sliding door that has a body is driven by where the body is, not by the distance that was asked of it: the body follows a frame or two late and keeps going only as far as it is told to, so adding up what was asked stopped it short (by 3 to 15 percent in medsci1) with the script believing it was open.
-- It asks for the door's speed, eased off over the last of the way so it does not go past, and a door that cannot move (something is in its way) lets go after half a second
local closedLocation, openLocation = nil, nil
if not isRotating then
	local rest = transform.position
	local here = Vector3f( rest.x, rest.y, rest.z )
	local travel = moveAxis * (openPos - closedPos)
	if status == 1 then openLocation = here; closedLocation = here - travel
	else closedLocation = here; openLocation = here + travel end
end
local stalled, lastAlong = 0.0, nil
local function driveSliding()
	local target = (state == 1) and openLocation or closedLocation
	local position = transform.position
	local remaining = (target - position):dot(moveAxis)
	local along = position:dot(moveAxis)
	local asked = math.min(speed, math.abs(remaining) * 15.0)
	-- (it asked for `asked` a second and moved less than a tenth of that: jitter against whatever is in its way is not moving)
	if lastAlong and asked > 0.05 and math.abs(along - lastAlong) < 0.1 * asked * time.delta() then stalled = stalled + time.delta() else stalled = 0.0 end
	lastAlong = along
	if math.abs(remaining) <= 0.002 or stalled > 0.5 then
		physicsBody:setVelocity(Vector3f(0, 0, 0))
		stalled, lastAlong = 0.0, nil
		if state == 1 then finishOpening() else finishClosing() end
		return
	end
	physicsBody:setVelocity(moveAxis * (remaining > 0 and asked or -asked))
end

ent:bind("tick", function(self)
	if atRest and (state == 0 or state == 2) then return false end

	if not isRotating and physicsBody:initialized() and (state == 1 or state == 3) then
		atRest = false
		driveSliding()
		return
	end

	local deltaMove = 0
	local step = time.delta() * speed

	if state == 1 then
		deltaMove = step
		currentDistance = currentDistance + step

		if currentDistance >= targetDistance then
			deltaMove = deltaMove - (currentDistance - targetDistance)
			currentDistance = targetDistance
			finishOpening()
		end

	elseif state == 3 then
		deltaMove = -step
		currentDistance = currentDistance - step

		if currentDistance <= 0 then
			deltaMove = deltaMove - currentDistance
			currentDistance = 0
			finishClosing()
		end
	end

	if deltaMove ~= 0 then
		atRest = false
		local finalMove = deltaMove * polarity

		if isRotating then
			-- (about the door's own axis, in the world's frame: a door that is turned in the world, 414 of medsci1 is a half turn about its bank, has its axis the other way)
			local rot = Quaternion.axisAngle(moveAxis, finalMove)
			if physicsBody:initialized() then
				physicsBody:applyRotation(rot)
			else
				transform:rotate(rot)
			end
		else
			local vec = moveAxis * finalMove
			if physicsBody:initialized() then
				physicsBody:setVelocity(moveAxis * (finalMove / time.delta()))
			else
				transform.position = transform.position + vec
			end
		end
	else
		if not isRotating and physicsBody:initialized() then
			physicsBody:setVelocity(Vector3f(0, 0, 0))
		end
		atRest = state == 0 or state == 2
		if atRest then return false end -- asleep until a message changes its state (setDoorState wakes it)
	end
end, { sleeps = true })

ent:addHook("link:Message.%UID%", function(payload)
	local msg = payload.message

	if msg == "TurnOn" then
		setDoorState("Open")
	elseif msg == "TurnOff" then
		setDoorState("Close")
	elseif msg == "Toggle" then
		if state == 0 or state == 3 then
			setDoorState("Open")
		else
			setDoorState("Close")
		end
	end
end)

-- what a record keeps of it (see uf/engine/record/entity.h): how far it has opened and which way it is going, when that is not where it begins. Where it is is the entity's, and is put back with this: its closed and open
-- places were taken from where it was when it was made, which is where its map put it
ent:bind("pack", function()
	if state == initialState and currentDistance == initialDistance then return nil end
	return { state = state, distance = currentDistance }
end, { unpack = function(t)
	if not t then return end
	state = t.state or state
	currentDistance = t.distance or currentDistance
	oldStateString = (state == 2 or state == 3) and "Open" or "Closed"
	atRest = false
	ent:wake()
end })
