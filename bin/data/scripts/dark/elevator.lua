local ent = ent
local scene = entities.currentScene()

local transform = ent:getComponent("Transform")
local physicsBody = ent:getComponent("PhysicsBody")
local metadata = ent:getComponent("Metadata")
local darkMeta = metadata["dark"] or {}

local defaultSpeed = 2.0 -- (for a path that does not say)
local speed = defaultSpeed
local state = 0
local currentTargetPos = nil
local activeWaypointDarkID = nil

local function findInitialWaypoint()
	local conns = darkMeta["connections"] or {}
	for _, conn in ipairs(conns) do
		if conn.flavor == "TPathInit" or conn.flavor == "TPathNext" or conn.flavor == "TPath" then
			return conn.target_id
		end
	end
	return nil
end

local currentWaypointID = findInitialWaypoint()
local initialWaypointID = currentWaypointID

local function getWaypointPos(darkID)
	if not darkID then return nil end
	local targetUID = _G.DarkTargets[darkID]
	if targetUID then
		local wpEnt = entities.get(targetUID)
		if wpEnt then
			return wpEnt:getComponent("Transform").position, targetUID
		end
	end
	return nil
end

-- how fast it goes to a waypoint: what the path that leads to it says, in metres a second (the loader converts it from the game's units)
local function legSpeed(darkID)
	local targetUID = darkID and _G.DarkTargets[darkID]
	local wpEnt = targetUID and entities.get(targetUID)
	if wpEnt then
		local incoming = (wpEnt:getComponent("Metadata")["dark"] or {})["incoming_connections"] or {}
		for _, conn in ipairs(incoming) do
			if conn.flavor == "TPath" and conn.speed then return tonumber(conn.speed) end
		end
	end
	return defaultSpeed
end

local function advanceWaypoint(darkID)
	local targetUID = _G.DarkTargets[darkID]
	if targetUID then
		local wpEnt = entities.get(targetUID)
		if wpEnt then
			local wpMeta = wpEnt:getComponent("Metadata")["dark"] or {}
			local conns = wpMeta["connections"] or {}
			for _, conn in ipairs(conns) do
				if conn.flavor == "TPathNext" or conn.flavor == "TPath" then
					return conn.target_id
				end
			end
		end
	end
	return nil
end

ent:bind("tick", function(self)
	if not ( state == 1 and currentTargetPos ) then return false end -- asleep until the entity is woken: setting `state` to 1 below does it
	do
		local myPos = transform.position
		local dir = currentTargetPos - myPos

		local dist = dir:norm()
		local step = time.delta() * speed

		if dist <= step then
			if physicsBody:initialized() then
				physicsBody:setVelocity(Vector3f(0, 0, 0))
			end
			transform.position = currentTargetPos
			state = 0

			local nextWp = advanceWaypoint(activeWaypointDarkID)
			if nextWp then
				currentWaypointID = nextWp
			end

		else
			local vel = dir:normalize() * speed
			if physicsBody:initialized() then
				physicsBody:setVelocity(vel)
			else
				transform.position = myPos + (vel * time.delta())
			end
		end
	end
	return true
end, { sleeps = true })

ent:addHook("link:Message.%UID%", function(payload)
	local msg = payload.message


	if (msg == "TurnOn" or msg == "TurnOff") and state == 0 then
		local targetPos, tUid = getWaypointPos(currentWaypointID)

		if targetPos and (transform.position - targetPos):norm() < 0.1 then
			local nextWp = advanceWaypoint(currentWaypointID)
			if nextWp then
				currentWaypointID = nextWp
				targetPos, tUid = getWaypointPos(currentWaypointID)
			end
		end

		if targetPos then
			currentTargetPos = targetPos
			activeWaypointDarkID = currentWaypointID
			speed = legSpeed(currentWaypointID)
			state = 1
			ent:wake() -- (the tick sleeps while it is not moving)
		end
	end
end)

-- what a record keeps of it (see uf/engine/record/entity.h): which waypoint it is at or going to, when that is not where it begins. Where it is is the entity's, put back with this
ent:bind("pack", function()
	if state == 0 and currentWaypointID == initialWaypointID then return nil end
	return { state = state, at = currentWaypointID, active = activeWaypointDarkID, speed = speed }
end, { unpack = function(t)
	if not t then return end
	currentWaypointID = t.at or currentWaypointID
	activeWaypointDarkID = t.active
	speed = t.speed or speed
	if t.state == 1 and activeWaypointDarkID then
		currentTargetPos = getWaypointPos(activeWaypointDarkID)
		if currentTargetPos then state = 1; ent:wake() end
	end
end })
