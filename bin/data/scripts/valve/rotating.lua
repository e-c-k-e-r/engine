-- a brush that spins about its origin (Source's func_rotating): its axis, speed (radians a second) and whether it is on and which way are the importer's
-- (metadata `rotating`); the inputs Start, Stop, Toggle, Reverse, StartForward, StartBackward and SetSpeed (a share of its most) say what it does
local ent = ent
local metadata = ent:getComponent("Metadata")
local rotating = metadata["rotating"] or {}

local transform = ent:getComponent("Transform")
local physicsBody = ent:getComponent("PhysicsBody")

local axisList = rotating["axis"] or { 0, 1, 0 }
local axis = Vector3f(axisList[1], axisList[2], axisList[3]):normalize()
local most = tonumber(rotating["speed"]) or math.rad(100)
local share = rotating["on"] and 1.0 or 0.0
local direction = rotating["reverse"] and -1.0 or 1.0

ent:bind( "tick", function(self)
	if share == 0 then return end
	local rot = Quaternion.axisAngle(axis, most * share * direction * time.delta())
	if physicsBody:initialized() then
		physicsBody:applyRotation(rot)
	else
		transform:rotate(rot)
	end
end )

ent:addHook( "io:Input.%UID%", function( payload )
	local input = payload.input
	if input == "Start" then share = 1.0
	elseif input == "Stop" then share = 0.0
	elseif input == "Toggle" then share = share == 0 and 1.0 or 0.0
	elseif input == "Reverse" then direction = -direction
	elseif input == "StartForward" then share = 1.0; direction = rotating["reverse"] and -1.0 or 1.0
	elseif input == "StartBackward" then share = 1.0; direction = rotating["reverse"] and 1.0 or -1.0
	elseif input == "SetSpeed" then share = math.max( 0.0, math.min( 1.0, tonumber(payload.parameter) or share ) )
	end
end )

-- what a record keeps of it (see uf/engine/record/entity.h): nothing while it is as it began; one that has turned is not said, and is not let go of
local initialShare, initialDirection = share, direction
ent:bind( "pack", function()
	if share == initialShare and direction == initialDirection and share == 0 then return nil end
	return { cannot = function() end }
end )
