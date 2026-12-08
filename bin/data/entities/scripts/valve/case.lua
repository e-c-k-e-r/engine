local ent = ent
local metadata = ent:getComponent("Metadata")
local metadataValve = metadata["valve"] or {}

-- (Source's logic_case: Case01 .. Case16 are the values; `InValue` with one of them fires the OnCase01 .. OnCase16 of it, with none `OnDefault`; `PickRandom` fires one of the cases that are set)
local MAX_CASES = 16
local cases = {}
local numbered = {}
for i = 1, MAX_CASES do
	local value = metadataValve[string.format("Case%02d", i)]
	if value ~= nil and tostring(value) ~= "" then
		cases[i] = tostring(value)
		table.insert(numbered, i)
	end
end

local lastRandom = nil

local function fire( i, payload )
	ent:callHook("io:FireOutput.%UID%", { output = string.format("OnCase%02d", i), parameter = cases[i], activator = payload.activator })
end

ent:addHook("io:Input.%UID%", function( payload )
	local input = payload.input

	if input == "InValue" then
		local p = (payload.parameter == nil) and "" or tostring(payload.parameter)
		for i = 1, MAX_CASES do
			if cases[i] and (string.lower(cases[i]) == string.lower(p) or (tonumber(cases[i]) ~= nil and tonumber(cases[i]) == tonumber(p))) then
				fire( i, payload )
				return
			end
		end
		ent:callHook("io:FireOutput.%UID%", { output = "OnDefault", parameter = p, activator = payload.activator })
	elseif input == "PickRandom" or input == "PickRandomShuffle" then
		if #numbered == 0 then return end
		local pick = numbered[math.random(1, #numbered)]
		-- a shuffle does not give the same one twice in a row (when there are others)
		if input == "PickRandomShuffle" and #numbered > 1 then
			while pick == lastRandom do pick = numbered[math.random(1, #numbered)] end
		end
		lastRandom = pick
		fire( pick, payload )
	end
end)

-- what a record keeps of it (see uf/engine/record/entity.h): nothing: what it holds is made again as it is when it is
ent:bind("pack", function() end)
