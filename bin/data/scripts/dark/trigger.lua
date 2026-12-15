local ent = ent
local scene = entities.currentScene()
local physicsBody = ent:getComponent("PhysicsBody")
local metadata = ent:getComponent("Metadata")
local darkMeta = metadata["dark"] or {}

local touching = {}

local tripFlags = darkMeta["trip_flags"] or 0
local triggerOnEnter = bit.band(tripFlags, 1) ~= 0 or tripFlags == 0
local triggerOnExit  = bit.band(tripFlags, 2) ~= 0
local triggerOnce	= bit.band(tripFlags, 8) ~= 0
local triggerPlayer  = bit.band(tripFlags, 32) ~= 0
local hasFired = false

ent:bind( "tick", function(self)
	if not physicsBody:initialized() then return end
	if triggerOnce and hasFired then return false end -- nothing left to do (it is called again only when the entity is woken: a collision)

	local currentCollisions = {}

	-- (the uids of what touches it: a table of numbers, where the events were a table of userdata that each took a few calls into the engine to read)
	for _, otherUid in ipairs( physicsBody:getTouching() ) do
		currentCollisions[otherUid] = true

		if triggerPlayer then
			local otherEnt = entities.get( otherUid )
			if not otherEnt or otherEnt:name() ~= "Player" then return end
		end

		if not touching[otherUid] then
			touching[otherUid] = true
			if triggerOnEnter then
				ent:queueHook("link:Broadcast.%UID%", { message = "TurnOn" }, 0)
				if triggerOnce then hasFired = true end
			end
		end
	end

	for uid, _ in pairs(touching) do
		if not currentCollisions[uid] then
			touching[uid] = nil
			if triggerOnExit and not (triggerOnce and hasFired) then
				ent:queueHook("link:Broadcast.%UID%", { message = "TurnOn" }, 0)
				if triggerOnce then hasFired = true end
			elseif triggerOnEnter then
				ent:queueHook("link:Broadcast.%UID%", { message = "TurnOff" }, 0)
			end
		end
	end

	-- asleep (not called, no Lua at all) until the entity is woken (a collision wakes it), while nothing is touching it: this is what almost every trigger does almost every frame
	return next(touching) ~= nil
end, { sleeps = true } )

-- what a record keeps of it (see uf/engine/record/entity.h): that it has fired, for one that does it once. Who is touching it is not: it is seen again when it is made again
ent:bind( "pack", function()
	if triggerOnce and hasFired then return { fired = true } end
end, { unpack = function(t)
	if t and t.fired then hasFired = true; ent:wake() end
end } )
