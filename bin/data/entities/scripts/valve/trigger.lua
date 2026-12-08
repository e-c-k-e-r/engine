local ent = ent
local scene = entities.currentScene()
local metadata = ent:getComponent("Metadata")
local metadataValve = metadata["valve"] or {}
local physicsBody = ent:getComponent("PhysicsBody")

local timer = Timer.new()
if not timer:running() then
	timer:start()
end

local classname = metadataValve["classname"] or "trigger_multiple"
local wait = tonumber(metadataValve["wait"]) or 0.2
local isActive = true
-- (Source's `StartDisabled`, and the `Enable` / `Disable` / `Toggle` inputs: a disabled trigger touches nothing; isActive is only for a trigger_once that has gone off)
local enabled = (tonumber(metadataValve["StartDisabled"]) or 0) == 0

if classname == "trigger_once" then
	wait = -1
end

local touching = {}
local nextTriggerTime = 0

ent:addHook("io:Input.%UID%", function( payload )
	local input = payload.input
	if input == "Enable" then
		enabled = true
	elseif input == "Disable" then
		enabled = false
		touching = {}
	elseif input == "Toggle" then
		enabled = not enabled
		if not enabled then touching = {} end
	end
end)

ent:bind( "tick", function(self)
	if not isActive or not enabled or not physicsBody:initialized() then return end

	local currentCollisions = {}
	local collisionEvents = physicsBody:getCollisionEvents()

	for i, event in ipairs(collisionEvents) do
		local other = nil
		if event.a:getObject():uid() == ent:uid() then
			other = event.b
		elseif event.b:getObject():uid() == ent:uid() then
			other = event.a
		end

		if other then
			local uid = other:getObject():uid()
			currentCollisions[uid] = true

			if not touching[uid] then
				touching[uid] = true
				ent:queueHook("io:FireOutput.%UID%", { output = "OnStartTouch", activator = uid }, 0)

				if wait == -1 or timer:elapsed() >= nextTriggerTime then
					ent:queueHook("io:FireOutput.%UID%", { output = "OnTrigger", activator = uid }, 0)

					if wait == -1 then
						isActive = false
						--entities.destroy(ent)
						return
					else
						nextTriggerTime = timer:elapsed() + wait
					end
				end
			end
		end
	end

	for uid, _ in pairs(touching) do
		if not currentCollisions[uid] then
			touching[uid] = nil
			ent:queueHook("io:FireOutput.%UID%", { output = "OnEndTouch", activator = uid }, 0)
		end
	end
end )

-- what a record keeps of it (see uf/engine/record/entity.h): whether it is enabled and still to fire, and how long it waits to again, when that is not how it began
local initialEnabled = enabled
ent:bind( "pack", function()
	local left = math.max( 0.0, nextTriggerTime - timer:elapsed() )
	if isActive and enabled == initialEnabled and left == 0.0 then return nil end
	return { active = isActive, enabled = enabled, left = left }
end, { unpack = function(t)
	if not t then return end
	isActive, enabled = t.active, t.enabled
	nextTriggerTime = timer:elapsed() + ( t.left or 0.0 )
end } )
