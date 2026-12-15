local ent = ent
local metadata = ent:getComponent("Metadata")
local metadataValve = metadata["valve"] or {}

local timer = Timer.new()
if not timer:running() then
	timer:start()
end

-- (Source's logic_timer: `RefireTime` seconds between OnTimer, or with `UseRandomTime` one between `LowerRandomBound` and `UpperRandomBound`; `Enable`, `Disable`, `Toggle`, `ResetTimer`, `FireTimer`,
-- `RefireTime`, `LowerRandomBound`, `UpperRandomBound`, `AddToTimer`, `SubtractFromTimer`)
local refireTime = tonumber(metadataValve["RefireTime"]) or 10.0
local useRandom = (tonumber(metadataValve["UseRandomTime"]) or 0) ~= 0
local lowerBound = tonumber(metadataValve["LowerRandomBound"]) or 0.0
local upperBound = tonumber(metadataValve["UpperRandomBound"]) or 0.0

local enabled = (tonumber(metadataValve["StartDisabled"]) or 0) == 0

local function interval()
	local value = refireTime
	if useRandom then
		value = lowerBound + math.random() * math.max( 0.0, upperBound - lowerBound )
	end
	return math.max(0.01, value)
end

local nextFire = timer:elapsed() + interval()

ent:bind( "tick", function(self)
	if not enabled then return end

	if timer:elapsed() >= nextFire then
		ent:queueHook("io:FireOutput.%UID%", { output = "OnTimer" }, 0)
		nextFire = timer:elapsed() + interval()
	end
end )

ent:addHook("io:Input.%UID%", function( payload )
	local input = payload.input
	local number = tonumber(payload.parameter)

	if input == "Enable" then
		enabled = true
		nextFire = timer:elapsed() + interval()
	elseif input == "Disable" then
		enabled = false
	elseif input == "Toggle" then
		enabled = not enabled
		if enabled then
			nextFire = timer:elapsed() + interval()
		end
	elseif input == "ResetTimer" or input == "Reset" then
		nextFire = timer:elapsed() + interval()
	elseif input == "FireTimer" then
		ent:callHook("io:FireOutput.%UID%", { output = "OnTimer", activator = payload.activator })
	elseif input == "RefireTime" and number then
		refireTime = number
	elseif input == "LowerRandomBound" and number then
		lowerBound = number
	elseif input == "UpperRandomBound" and number then
		upperBound = number
	elseif input == "AddToTimer" and number then
		nextFire = nextFire + number
	elseif input == "SubtractFromTimer" and number then
		nextFire = nextFire - number
	end
end)

-- what a record keeps of it (see uf/engine/record/entity.h): whether it is enabled, its times and how long it is until it fires, which it goes on from
ent:bind( "pack", function()
	return { enabled = enabled, refire = refireTime, lower = lowerBound, upper = upperBound, left = math.max( 0.0, nextFire - timer:elapsed() ) }
end, { unpack = function(t)
	if not t then return end
	enabled, refireTime, lowerBound, upperBound = t.enabled, t.refire, t.lower, t.upper
	nextFire = timer:elapsed() + ( t.left or interval() )
end } )
