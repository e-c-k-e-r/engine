local ent = ent
local scene = entities.currentScene()
local controller = entities.controller()

local timer = Timer.new()
if not timer:running() then
	timer:start()
end

local state = 0
local currentDistance = 0
local goal = nil -- (where a func_movelinear's SetPosition sends it, a share of the way; nil: all the way open or shut)
local polarity = 1

local transform = ent:getComponent("Transform")
local physicsBody = ent:getComponent("PhysicsBody")

-- what it is said to be (the importer's door.*, a Source map's noises); what is made of it is made again as one is changed
local configure
local props = ent:properties( "door", {
	speed = { 100.0, "how fast it moves: metres a second, a turning one's degrees", min = 0 },
	wait = { 4.0, "seconds before it goes back (-1: it stays)" },
	axis = { nil, "what it turns about (none: it slides)", kind = "vec3" },
	distance = { 90.0, "how far it turns, degrees (less than 0: the other way)" },
	direction = { nil, "the way it slides", kind = "vec3" },
	lip = { 8.0, "how much of it is left where it slides to" },
	travel = { nil, "how far it slides (none: its size less its lip)", kind = "float" },
	spawnflags = { 0, "Source's flags: 2 reversed, 16 one way, 32 a toggle, 256 opened by use", kind = "int" },
	use = { nil, "it is opened by use (none: as its flags say)", kind = "bool" },
	units = { 0.0254, "metres a unit of its map (what SetSpeed says)", was = "valve.metersPerUnit" },
	sounds = {
		locked = { "doors/default_locked.wav", "what it plays when it is used and does not open" },
		move = { "doors/default_move.wav", "what it plays as it starts to move", was = "valve.noise1" },
		stop = { "doors/default_stop.wav", "what it plays as it stops", was = "valve.noise2" },
	},
}, function() configure() end )

local speed, wait, flags, isRotating, useOpens
local targetDistance = 0
local moveDir = Vector3f(0, 0, 0)
local rotAxis = Vector3f(0, 1, 0)

configure = function()
	speed, wait, flags = props.speed, props.wait, props.spawnflags
	if (math.floor(flags / 32) % 2) ~= 0 then wait = -1 end -- (a toggle)
	isRotating = props.axis ~= nil
	local closed = state == 0 and currentDistance == 0 -- (which way it goes is said only from shut: an open one goes back the way it came)
	targetDistance = 0
	moveDir = Vector3f(0, 0, 0)
	rotAxis = Vector3f(0, 1, 0)

	if isRotating then
		rotAxis = props.axis:normalize()
		local dist = props.distance
		if closed then
			polarity = (math.floor(flags / 2) % 2) ~= 0 and 1 or -1
			if dist < 0 then polarity = polarity * -1 end
		end
		targetDistance = math.rad(math.abs(dist))
		speed = math.rad(speed)
	else
		if closed then polarity = 1 end
		local dir = props.direction
		if dir then moveDir = dir:normalize() end

		local lip = props.lip

		if props.travel then
			-- (how far it goes, said: a func_movelinear's)
			targetDistance = props.travel
		elseif physicsBody:initialized() then
			local obb = OBB(physicsBody:bounds())
			local size = obb.extent * 2.0

			local travelSize = math.abs(moveDir:dot(size))

			if travelSize < 0.8 then
				travelSize = 2.4
			end

			targetDistance = travelSize - lip
		else
			targetDistance = 2.4 - lip
		end

		if targetDistance <= 0 then targetDistance = 0.1 end
	end
	-- whether it is opened by use: the importer says (a model's door, a func_movelinear), else a func_door's flag (256)
	useOpens = props.use
	if useOpens == nil then useOpens = (math.floor(flags / 256) % 2) ~= 0 end
end
configure()

local soundEmitter = ent

local playSound = function( key, loop )
	if not loop then loop = false end
	local url = "valve://sound/" .. key
	soundEmitter:queueHook("sound:Emit.%UID%", {
		filename = string.resolveURI(url),
		spatial = true, streamed = true, volume = "sfx", loop = loop
	}, 0)
end

local function toggleDoor( payload )
	if state == 0 or state == 3 then
		state = 1
		playSound(props.sounds.move)

	   if isRotating and payload.uid ~= nil then
			local isOneWay = (math.floor(flags / 16) % 2) ~= 0

			if not isOneWay then
				local user = entities.get( payload.user )
				if user and physicsBody:initialized() then
					local userPos = user:getComponent("Transform").position

					local obb = OBB(physicsBody:bounds())
					local doorCenter = obb.center
					local hingePos = transform.position

					local doorBlade = doorCenter - hingePos
					local doorNormal = rotAxis:cross(doorBlade):normalize()

					local delta = userPos - doorCenter

					if doorNormal:dot(delta) > 0 then
						polarity = 1
					else
						polarity = -1
					end

					if props.distance < 0 then
						polarity = polarity * -1
					end
				end
			end
		end
	elseif state == 2 then
		state = 3
		playSound(props.sounds.move)
	end
end

-- on tick
ent:bind( "tick", function(self)
	local deltaMove = 0
	local step = time.delta() * speed

	if state == 1 then
		deltaMove = step
		currentDistance = currentDistance + step

		local limit = goal or targetDistance
		if currentDistance >= limit then
			deltaMove = deltaMove - (currentDistance - limit)
			currentDistance = limit
			state = 2
			timer:reset()
			playSound(props.sounds.stop)

			if not goal then ent:queueHook("io:FireOutput.%UID%", { output = "OnOpen" }, 0) end
			goal = nil
		end
	elseif state == 3 then
		deltaMove = -step
		currentDistance = currentDistance - step

		local floor = goal or 0
		if currentDistance <= floor then
			deltaMove = deltaMove - (currentDistance - floor)
			currentDistance = floor
			state = floor > 0 and 2 or 0
			playSound(props.sounds.stop)
			goal = nil
		end
	elseif state == 2 and wait >= 0 then
		if timer:elapsed() >= wait then
			state = 3
			playSound(props.sounds.move)
		end
	end

	if deltaMove ~= 0 then
		local finalMove = deltaMove * polarity

		if isRotating then
			local rot = Quaternion.axisAngle(rotAxis, finalMove)
			if physicsBody:initialized() then
				physicsBody:applyRotation(rot)
			else
				transform:rotate(rot)
			end
		else
			local vec = moveDir * finalMove
			if physicsBody:initialized() then
				physicsBody:setVelocity(moveDir * (finalMove / time.delta()))
			else
				transform.position = transform.position + vec
			end
		end
	else
		if not isRotating and physicsBody:initialized() then
			physicsBody:setVelocity(Vector3f(0,0,0))
		end
	end
end )

-- on use
ent:addHook( "entity:Use.%UID%", function( payload )
	if payload.user == ent:uid() then return end

	if useOpens then
		toggleDoor( payload )

		ent:queueHook("io:FireOutput.%UID%", { output = "OnUse" }, 0)
	else
		playSound(props.sounds.locked)
	end
end )

ent:addHook("io:Input.%UID%", function( payload )
	local input = payload.input
	print(ent:name() .. " received I/O Input: " .. input)

	local mockPayload = {
		user = payload.caller,
		uid = ent:uid()
	}

	if input == "Open" or input == "Close" or input == "Toggle" or input == "Use" then goal = nil end
	if input == "SetPosition" then
		-- (a share of the way: a func_movelinear's)
		goal = math.max( 0.0, math.min( 1.0, tonumber(payload.parameter) or 0.0 ) ) * targetDistance
		if goal > currentDistance then state = 1 elseif goal < currentDistance then state = 3 else goal = nil end
	elseif input == "SetSpeed" and not isRotating then
		props.speed = math.max( 0.0, tonumber(payload.parameter) or 0.0 ) * props.units
	elseif input == "Open" and state == 2 and currentDistance < targetDistance then
		state = 1 -- (from where SetPosition left it, on to the whole way)
	elseif input == "Open" and (state == 0 or state == 3) then
		toggleDoor(mockPayload)
	elseif input == "Close" and (state == 2 or state == 1) then
		toggleDoor(mockPayload)
	elseif input == "Toggle" or input == "Use" then
		toggleDoor(mockPayload)
	end
end)

-- what a record keeps of it (see uf/engine/record/entity.h): nothing while it is as it began. A door that has moved is not said (what it is doing is the entity's pose and its body's, which are not put back together here yet): it is not let go of
local initialState, initialDistance = state, currentDistance
ent:bind( "pack", function()
	if state == initialState and currentDistance == initialDistance then return nil end
	return { cannot = function() end }
end )
