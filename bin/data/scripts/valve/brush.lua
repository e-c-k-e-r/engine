-- a brush that is turned off and on (Source's func_brush): Disable leaves it out of the draws and of every collision, Enable puts it back, Toggle does
-- either; StartDisabled starts it off. (Applied from its tick: its body and its node's instance may come after the script)
local ent = ent
local metadata = ent:getComponent("Metadata")
local metadataValve = metadata["valve"] or {}
local physics = metadata["physics"] or {}
local physicsBody = ent:getComponent("PhysicsBody")
local category = physics["category"] or "static"

local enabled = (tonumber(metadataValve["StartDisabled"]) or 0) == 0
local shown, collides = true, true -- (what is applied)

ent:bind( "tick", function(self)
	if shown ~= enabled and ent:setHidden( not enabled ) then shown = enabled end
	if collides ~= enabled and physicsBody:initialized() then
		physicsBody:setCategory( enabled and category or "none" )
		collides = enabled
	end
end )

ent:addHook( "io:Input.%UID%", function( payload )
	local input = payload.input
	if input == "Enable" then enabled = true
	elseif input == "Disable" then enabled = false
	elseif input == "Toggle" then enabled = not enabled
	end
end )

-- what a record keeps of it (see uf/engine/record/entity.h): nothing while it is as it began; one turned the other way is not said, and is not let go of
local initial = enabled
ent:bind( "pack", function()
	if enabled == initial then return nil end
	return { cannot = function() end }
end )
