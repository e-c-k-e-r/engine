local ent = ent
local metadata = ent:getComponent("Metadata")
local metadataValve = metadata["valve"] or {}

-- (Source's math_counter: `startvalue`, `min`, `max`; `Add`, `Subtract`, `Multiply`, `Divide`, `SetValue`, `SetValueNoFire`, `SetHitMax`, `SetHitMin`, `GetValue`, `Enable`, `Disable`;
-- outputs `OutValue` (with the value), `OnHitMin`, `OnHitMax` (when the value gets there), `OnChangedFromMin`, `OnChangedFromMax`, `OnGetValue`. With no min and no max the value is not held to anything)
local value = tonumber(metadataValve["startvalue"]) or 0
local minValue = tonumber(metadataValve["min"]) or 0
local maxValue = tonumber(metadataValve["max"]) or 0
local enabled = (tonumber(metadataValve["StartDisabled"]) or 0) == 0

local hitMin, hitMax = false, false

local function output( name, parameter, payload )
	ent:callHook("io:FireOutput.%UID%", { output = name, parameter = parameter, activator = payload and payload.activator })
end

local function update( newValue, payload )
	if minValue ~= 0 or maxValue ~= 0 then
		if newValue < minValue then newValue = minValue
		elseif newValue > maxValue then newValue = maxValue end
	end

	if value == minValue and newValue ~= minValue then output( "OnChangedFromMin", nil, payload ) end
	if value == maxValue and newValue ~= maxValue then output( "OnChangedFromMax", nil, payload ) end

	value = newValue
	output( "OutValue", value, payload )

	if minValue ~= 0 or maxValue ~= 0 then
		if value == minValue then
			if not hitMin then hitMin = true output( "OnHitMin", nil, payload ) end
		else
			hitMin = false
		end
		if value == maxValue then
			if not hitMax then hitMax = true output( "OnHitMax", nil, payload ) end
		else
			hitMax = false
		end
	end
end

ent:addHook("io:Input.%UID%", function( payload )
	local input = payload.input

	if input == "Enable" then enabled = true return end
	if input == "Disable" then enabled = false return end
	if not enabled then return end

	local number = tonumber(payload.parameter)

	if input == "Add" and number then update( value + number, payload )
	elseif input == "Subtract" and number then update( value - number, payload )
	elseif input == "Multiply" and number then update( value * number, payload )
	elseif input == "Divide" and number and number ~= 0 then update( value / number, payload )
	elseif input == "SetValue" and number then update( number, payload )
	elseif input == "SetValueNoFire" and number then
		if minValue ~= 0 or maxValue ~= 0 then number = math.max( minValue, math.min( maxValue, number ) ) end
		value = number
	elseif input == "SetHitMax" and number then maxValue = number update( value, payload )
	elseif input == "SetHitMin" and number then minValue = number update( value, payload )
	elseif input == "GetValue" then output( "OnGetValue", value, payload )
	end
end)

-- what a record keeps of it (see uf/engine/record/entity.h): its value, its bounds and whether it is enabled, when they are not what it began with
local initial = { value = value, min = minValue, max = maxValue, enabled = enabled }
ent:bind( "pack", function()
	if value == initial.value and minValue == initial.min and maxValue == initial.max and enabled == initial.enabled and not hitMin and not hitMax then return nil end
	return { value = value, min = minValue, max = maxValue, enabled = enabled, hitMin = hitMin, hitMax = hitMax }
end, { unpack = function(t)
	if not t then return end
	value, minValue, maxValue = t.value, t.min, t.max
	enabled = t.enabled
	hitMin, hitMax = t.hitMin or false, t.hitMax or false
end } )
