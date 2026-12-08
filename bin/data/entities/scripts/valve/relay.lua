local ent = ent
local metadata = ent:getComponent("Metadata")
local metadataValve = metadata["valve"] or {}

local timer = Timer.new()
if not timer:running() then
	timer:start()
end

-- (Source's logic_relay: `Trigger` fires `OnTrigger`; `Enable`/`Disable`/`Toggle` say whether it does; `OnSpawn` fires at the start. The delays are the connections' own)
local flags = tonumber(metadataValve["spawnflags"]) or 0
local triggerOnce = (math.floor(flags / 1) % 2) ~= 0
local enabled = (tonumber(metadataValve["StartDisabled"]) or 0) == 0
local spent = false
local spawned = false

ent:addHook("io:Input.%UID%", function( payload )
	local input = payload.input

	if input == "Enable" then
		enabled = true
	elseif input == "Disable" then
		enabled = false
	elseif input == "Toggle" then
		enabled = not enabled
	elseif input == "Trigger" then
		if not enabled or spent then return end
		if triggerOnce then spent = true end
		ent:callHook("io:FireOutput.%UID%", { output = "OnTrigger", activator = payload.activator })
	end
end)

-- OnSpawn waits for the rest of the map to have its targets
ent:bind( "tick", function(self)
	if spawned or timer:elapsed() < 1.0 then return end
	spawned = true
	ent:callHook("io:FireOutput.%UID%", { output = "OnSpawn" })
end )

-- what a record keeps of it (see uf/engine/record/entity.h): whether it is enabled when that is not how it began, that it is spent, and that it has fired its OnSpawn (not fired again)
local initialEnabled = enabled
ent:bind( "pack", function()
	if enabled == initialEnabled and not spent and not spawned then return nil end
	return { enabled = enabled, spent = spent, spawned = spawned }
end, { unpack = function(t)
	if not t then return end
	if t.enabled ~= nil then enabled = t.enabled end
	spent = t.spent or spent
	spawned = t.spawned or spawned
end } )
