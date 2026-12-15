-- logs every input it is sent ("Input" or "Input=parameter") in _G.IOLog, for the tests of the I/O scripts to read (scenes/dev/io, .agents/io_test.py)
local ent = ent
_G.IOLog = _G.IOLog or {}

ent:addHook("io:Input.%UID%", function( payload )
	local line = tostring(payload.input)
	if payload.parameter ~= nil and tostring(payload.parameter) ~= "" then line = line .. "=" .. tostring(payload.parameter) end
	table.insert(_G.IOLog, line)
end)
