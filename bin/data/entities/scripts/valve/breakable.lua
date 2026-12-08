local ent = ent
local metadata = ent:getComponent("Metadata")
local metadataValve = metadata["valve"] or {}
local physicsBody = ent:getComponent("PhysicsBody")

local health = tonumber(metadataValve["health"]) or 100.0
local flags = tonumber(metadataValve["spawnflags"]) or 0
local unbreakable = (math.floor(flags / 1) % 2) ~= 0
local damageScale = tonumber(metadataValve["damagescale"]) or 1.0

local alive = true

-- Source's: what it sounds like when it breaks is by what it is made of (`material`, func_break.cpp), and the sounds of each are in its sound scripts (`Breakable.MatGlass` and the others of
-- scripts/game_sounds_physics.txt, a wave or a few to choose from). The entity is gone as it breaks, so it is the player's emitter that plays it, at the volume the distance leaves
local breakSounds = {
	[0] = "Breakable.MatGlass", [1] = "Breakable.MatWood", [2] = "Breakable.MatMetal", [3] = "Breakable.MatFlesh", [4] = "Breakable.MatConcrete",
	[5] = "Breakable.Ceiling", [6] = "Breakable.Computer", [7] = "Breakable.MatGlass", [8] = "Breakable.MatConcrete",
}

local function breakSound()
	local name = breakSounds[tonumber(metadataValve["material"]) or 0]
	local player = entities.controller()
	if not name or not player then return end
	local scripts = io.read("valve://scripts/game_sounds_physics.txt")
	local start = string.find(scripts, '"' .. name .. '"', 1, true)
	if not start then return end
	local open = string.find(scripts, "{", start, true)
	local close = open and string.find(scripts, "}", open, true)
	if not close then return end
	-- (a rndwave has its own braces: the entry ends at the closing brace that matches the first)
	local depth, at = 0, open
	while at <= #scripts do
		local c = string.sub(scripts, at, at)
		if c == "{" then depth = depth + 1 elseif c == "}" then depth = depth - 1; if depth == 0 then break end end
		at = at + 1
	end
	local waves = {}
	for wave in string.gmatch(string.sub(scripts, open, at), '"wave"%s+"([^"]+)"') do
		wave = string.gsub(wave, "^[%*#@<>%^%)%(%$%?!~%%]+", "") -- (what a sound script puts before a name to say how it is played)
		waves[#waves + 1] = wave
	end
	if #waves == 0 then return end
	local here = ent:getComponent("Transform"):flatten().position
	local there = player:getComponent("Transform"):flatten().position
	local dx, dy, dz = here.x - there.x, here.y - there.y, here.z - there.z
	local distance = math.sqrt(dx * dx + dy * dy + dz * dz)
	local volume = math.max(0.05, math.min(1.0, 1.0 / (1.0 + (distance / 8.0) ^ 2)))
	player:callHook("sound:Emit.%UID%", {
		filename = string.resolveURI("valve://sound/" .. waves[math.random(#waves)], metadata["system"]["root"]),
		spatial = false,
		volume = volume,
		unique = false,
	})
end

local function destroy()
	if not alive then return end
	alive = false
	breakSound()
	ent:queueHook("io:FireOutput.%UID%", { output = "OnBreak" }, 0)
	entities.destroy(ent)
end

-- What breaks it is an impact: a body that arrives at it fast, once, as it first touches it (`approach`, the speed the two were closing at as the physics step began, in metres a second: the impulse of a contact is not
-- one, it is what the solver gave and a share of it for each point). The damage is what it hit with: the speed times the mass of what hit it. Not what leans on it, or is pushed against it, or the player walking into it
-- (the player is driven by its velocity: its walk is 3 metres a second, a run 6, which is under `minSpeed` in the one and over in the other, so that the player has to be running at what it pushes to break it, and
-- the player's own body does not break it at all). A crate of health 1 was broken by a cardboard box that the player nudged against it, a vent of 50 by the player's own walk
local ENTER = 0
local minSpeed = 4.5
local counted = {}

ent:bind( "tick", function(self)
	if not alive or unbreakable then return end
	if not physicsBody:initialized() then return end

	local player = entities.controller()
	local playerUid = player and player:uid() or nil

	local collisionEvents = physicsBody:getCollisionEvents()
	for i, event in ipairs(collisionEvents) do
		if event.state == ENTER and event.approach >= minSpeed then
			local other = event.a:getObject():uid() == ent:uid() and event.b or event.a
			local otherUid = other:getObject():uid()
			local mass = other:getMass()
			local key = string.format('%.5f %.4f %.4f %.4f', event.approach, event.point.x, event.point.y, event.point.z)
			if otherUid ~= playerUid and mass > 0 and counted[otherUid] ~= key then
				counted[otherUid] = key
				health = health - (event.approach * mass * damageScale)
				if health <= 0 then
					destroy()
					break
				end
			end
		end
	end
end )

ent:addHook("io:Input.%UID%", function( payload )
	local input = payload.input

	if input == "Kill" or input == "Break" then
		destroy()
	end
end)

-- what a record keeps of it (see uf/engine/record/entity.h): nothing while it is whole and as it began; one that has been hurt is not said, and is not let go of
local initialHealth = health
ent:bind( "pack", function()
	if alive and health == initialHealth then return nil end
	return { cannot = function() end }
end )
