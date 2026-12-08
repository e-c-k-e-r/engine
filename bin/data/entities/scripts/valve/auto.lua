local ent = ent
local metadata = ent:getComponent("Metadata")
local metadataValve = metadata["valve"] or {}

local timer = Timer.new()
if not timer:running() then
	timer:start()
end

-- (Source's logic_auto: fires `OnMapSpawn` and, for a new game, `OnNewGame`, when the map has started. The others (OnLoadGame, OnMapTransition, OnBackgroundMap, ...) are about a game's saves and levels, which there are none of.
-- The start waits a moment, so that the entities of the map have their names)
local flags = tonumber(metadataValve["spawnflags"]) or 0
local removeOnFire = (math.floor(flags / 1) % 2) ~= 0
local fired = false

ent:bind( "tick", function(self)
	if fired or timer:elapsed() < 1.0 then return end
	fired = true
	ent:callHook("io:FireOutput.%UID%", { output = "OnMapSpawn" })
	ent:callHook("io:FireOutput.%UID%", { output = "OnNewGame" })
	if removeOnFire then ent:queueHook("io:Input.%UID%", { input = "Kill" }, 0.5) end
end )

-- what a record keeps of it (see uf/engine/record/entity.h): that it has fired, which is not fired again (what it fires is the map's start, and it is not made again)
ent:bind( "pack", function()
	if fired then return { fired = true } end
end, { unpack = function(t)
	if t and t.fired then fired = true end
end } )
