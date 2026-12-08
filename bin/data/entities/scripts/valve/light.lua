local ent = ent
local metadata = ent:getComponent("Metadata")
local metadataValve = metadata["valve"] or {}

local timer = Timer.new()
if not timer:running() then
	timer:start()
end

-- Source's light entities (light, light_spot, light_dynamic) can be switched (`TurnOn`, `TurnOff`, `Toggle`; a light flagged `Initially Dark` starts off) and can run a pattern of brightnesses:
-- a string of letters, 'a' being dark, 'm' normal and 'z' two and a half times that, one letter every tenth of a second, over and over (`SetPattern`, `FadeToPattern`; a `style` of 1 to 12 is one of the
-- patterns that Quake had, 0 is steady, 32 and up are the switchable ones; the `pattern` key is a pattern of its own). The brightness is the light's power times the letter's level.
local STYLES = {
	[0] = "m",
	[1] = "mmnmmommommnonmmonqnmmo",
	[2] = "abcdefghijklmnopqrstuvwxyzyxwvutsrqponmlkjihgfedcba",
	[3] = "mmmmmaaaaammmmmaaaaaabcdefgabcdefg",
	[4] = "mamamamamama",
	[5] = "jklmnopqrstuvwxyzyxwvutsrqponmlkj",
	[6] = "nmonqnmomnmomomno",
	[7] = "mmmaaaabcdefgmmmmaaaammmmmmmmmaaaaabcdefgmmmmmmm",
	[8] = "mmmaaammmaaammmabcdefaaaammmmabcdefmmmaaaa",
	[9] = "aaaaaaaazzzzzzzz",
	[10] = "mmamammmmammamamaaamammma",
	[11] = "abcdefghijklmnopqrrqponmlkjihgfedcba",
	[12] = "mmnnmmnnnmmnn",
}
local STEP = 0.1
local FADE = 1.0

local function level( pattern, index )
	local byte = string.byte( pattern, ((index - 1) % #pattern) + 1 ) or 109
	return math.max( 0, byte - 97 ) / 12.0
end

local pattern = "m"
if type(metadataValve["pattern"]) == "string" and metadataValve["pattern"] ~= "" then
	pattern = string.lower( metadataValve["pattern"] )
elseif tonumber(metadataValve["style"]) and STYLES[tonumber(metadataValve["style"])] then
	pattern = STYLES[tonumber(metadataValve["style"])]
end

local flags = tonumber(metadataValve["spawnflags"]) or 0
local enabled = (math.floor(flags / 1) % 2) == 0 -- (Initially Dark is 1)

local previousPattern, fadeStart = nil, nil
local base = nil -- the light's power, as it was made

local function lightMetadata()
	local m = ent:getComponent("LightBehavior::Metadata")
	return m
end

local function apply()
	local m = lightMetadata()
	if not m then return end
	if base == nil then
		-- (the light entity is made after this script is loaded: its power is what it was given, until this has changed it)
		if m.power <= 0 then return end
		base = m.power
	end

	local now = timer:elapsed()
	local index = math.floor( now / STEP ) + 1
	local value = level( pattern, index )
	-- a fade is from the pattern that was, over a second
	if previousPattern and fadeStart then
		local t = math.min( 1.0, (now - fadeStart) / FADE )
		value = level( previousPattern, index ) * (1.0 - t) + value * t
		if t >= 1.0 then previousPattern, fadeStart = nil, nil end
	end
	m.power = enabled and base * value or 0.0
end

-- the baked lightmaps of a switchable light (its style, 32 and up: faces that it lights have a lightmap of its own, which is how bright the light is: see lightmaps in the lua api). A style is shared by the lights of one name
local style = tonumber(metadataValve["style"]) or 0
local lastLevel = nil
local function applyLightmaps()
	if style < 32 then return end
	local now = timer:elapsed()
	local index = math.floor( now / STEP ) + 1
	local value = level( pattern, index )
	if previousPattern and fadeStart then
		local t = math.min( 1.0, (now - fadeStart) / FADE )
		value = level( previousPattern, index ) * (1.0 - t) + value * t
	end
	local lit = enabled and value or 0.0
	if lit ~= lastLevel then
		lastLevel = lit
		lightmaps.setLevel( style, lit )
	end
end

ent:bind( "tick", function(self)
	apply()
	applyLightmaps()
end )

ent:addHook("io:Input.%UID%", function( payload )
	local input = payload.input
	local text = payload.parameter and string.lower( tostring(payload.parameter) ) or ""

	if input == "TurnOn" then
		enabled = true
	elseif input == "TurnOff" then
		enabled = false
	elseif input == "Toggle" then
		enabled = not enabled
	elseif input == "SetPattern" and text ~= "" then
		pattern = text
		previousPattern, fadeStart = nil, nil
	elseif input == "FadeToPattern" and text ~= "" then
		previousPattern, fadeStart = pattern, timer:elapsed()
		pattern = text
	end
	apply()
	applyLightmaps()
end)

-- what a record keeps of it (see uf/engine/record/entity.h): whether it is on and its pattern, when that is not how it began (the light's power is what the light is made as, and is put to it by the next tick)
local initialEnabled, initialPattern = enabled, pattern
ent:bind( "pack", function()
	if enabled == initialEnabled and pattern == initialPattern then return nil end
	return { enabled = enabled, pattern = pattern }
end, { unpack = function(t)
	if not t then return end
	enabled, pattern = t.enabled, t.pattern or pattern
	previousPattern, fadeStart = nil, nil
	apply()
	applyLightmaps()
end } )
