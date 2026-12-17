local ent = ent
local metadata = ent:getComponent("Metadata")
local metadataValve = metadata["valve"] or {}

local timer = Timer.new()
if not timer:running() then
	timer:start()
end

local SOURCE_TO_METERS = tonumber(metadataValve["metersPerUnit"]) or 0.0254 -- (the loader says; the default is the one it has)

local transform = ent:getComponent("Transform")
local physicsBody = ent:getComponent("PhysicsBody")

local lip = (tonumber(metadataValve["lip"]) or 8.0) * SOURCE_TO_METERS
local wait = tonumber(metadataValve["wait"]) or 1.0
local flags = tonumber(metadataValve["spawnflags"]) or 0

-- Source's forward of angles (AngleVectors: cp cy, cp sy, -sp) in the engine's axes, as the importer puts a position (Source x, y, z -> -y, z, x)
local function forwardOf( pitch, yaw )
	local p, y = math.rad(pitch), math.rad(yaw)
	return Vector3f(-math.sin(y) * math.cos(p), -math.sin(p), math.cos(y) * math.cos(p))
end

-- movement direction: movedir (Source's angles "p y r"; a table is an engine vector already), else the angle key (-1 up, -2 down, else a yaw), else up
local moveDir = Vector3f(0, 1, 0)
local movedir = metadataValve["movedir"]
if type(movedir) == "table" then
	moveDir = Vector3f(movedir[1], movedir[2], movedir[3]):normalize()
elseif type(movedir) == "string" and movedir ~= "" then
	local p, y = movedir:match("^%s*(%S+)%s+(%S+)")
	if tonumber(p) and tonumber(y) then
		moveDir = forwardOf(tonumber(p), tonumber(y)):normalize()
	end
else
	local angle = tonumber(metadataValve["angle"])
	if angle then
		if angle == -1 then
			moveDir = Vector3f(0, 1, 0)
		elseif angle == -2 then
			moveDir = Vector3f(0, -1, 0)
		else
			moveDir = forwardOf(0, angle)
		end
	end
end

local pressTime = 0.5
if wait > 0 then
	pressTime = math.max(0.25, math.min(wait, 2.0))
end
-- how far it goes: as Source's, its size along its direction less its lip (buttons.cpp), known once its body is (until then its lip); none with "Don't move" (flag 1)
local dontMove = (flags % 2) == 1
local travel = dontMove and 0.0 or lip
local measured = dontMove
local speed = travel / pressTime
local function measure()
	if measured or not physicsBody:initialized() then return end
	measured = true
	local obb = OBB(physicsBody:bounds())
	local size = obb.extent * 2.0
	travel = math.max(0.0, math.abs(moveDir:dot(size)) - lip)
	speed = travel / pressTime
end

-- 0 = idle, 1 = pressing out, 2 = held, 3 = retracting
local state = 0
local currentDistance = 0

local function press()
	if state ~= 0 then return end
	measure()
	state = 1
	ent:queueHook("io:FireOutput.%UID%", { output = "OnPressed" }, 0)
	ent:queueHook("io:FireOutput.%UID%", { output = "OnUsed" }, 0)
end

local function release()
	if state == 2 then
		state = 3
	end
end

ent:bind( "tick", function(self)
	if state == 1 then
		local remaining = travel - currentDistance
		local move = math.min(time.delta() * speed, remaining)
		currentDistance = currentDistance + move
		transform.position = transform.position + moveDir * move

		if currentDistance >= travel then
			state = 2
			timer:reset()
			ent:queueHook("io:FireOutput.%UID%", { output = "OnIn" }, 0) -- (all the way in)
		end
	elseif state == 3 then
		local move = math.min(time.delta() * speed, currentDistance)
		currentDistance = currentDistance - move
		transform.position = transform.position - moveDir * move

		if currentDistance <= 0 then
			state = 0
			ent:queueHook("io:FireOutput.%UID%", { output = "OnOut" }, 0) -- (all the way back out)
			ent:queueHook("io:FireOutput.%UID%", { output = "OnUnpressed" }, 0)
		end
	elseif state == 2 and wait > 0 then
		if timer:elapsed() >= wait then
			state = 3
		end
	end

	-- press when touched (floor buttons)
	if state == 0 and physicsBody:initialized() then
		local collisionEvents = physicsBody:getCollisionEvents()
		for i, event in ipairs(collisionEvents) do
			local other = nil
			if event.a:getObject():uid() == ent:uid() then
				other = event.b
			elseif event.b:getObject():uid() == ent:uid() then
				other = event.a
			end

			if other then
				press()
				break
			end
		end
	end
end )

ent:addHook( "entity:Use.%UID%", function( payload )
	if payload.user == ent:uid() then return end
	press()
end )

ent:addHook("io:Input.%UID%", function( payload )
	local input = payload.input

	if input == "Press" or input == "Down" then
		press()
	elseif input == "Release" or input == "Up" or input == "Reset" then
		release()
	end
end)

-- what a record keeps of it (see uf/engine/record/entity.h): nothing while it is as it began; a button that is pressed or moving is not said, and is not let go of
local initialState, initialDistance = state, currentDistance
ent:bind( "pack", function()
	if state == initialState and currentDistance == initialDistance then return nil end
	return { cannot = function() end }
end )
