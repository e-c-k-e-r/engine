local ent = ent
local scene = entities.currentScene()
local metadata = ent:getComponent("Metadata")

-- assign targets
_G.IOTargets = _G.IOTargets or {}

local metadataValve = metadata["valve"] or {}
-- (a name is a string: one that is a number, from an older import, is the same name)
local targetname = metadataValve["targetname"] ~= nil and tostring(metadataValve["targetname"]) or nil
if targetname then
	local tname = targetname
	if not _G.IOTargets[tname] then
		_G.IOTargets[tname] = {}
	end

	local uid = ent:uid()
	local exists = false
	for _, id in ipairs(_G.IOTargets[tname]) do
		if id == uid then exists = true break end
	end
	if not exists then
		table.insert(_G.IOTargets[tname], uid)
	end
end

local pendingOutputs = {}

-- how long an output waits for a target that is not there (yet: the entities of a map load as they come, and a target's script may still be loading) before it is given up on
local PATIENCE = 10.0

-- the entities a name stands for: a targetname, a pattern with `*` in it, or one of Source's own (!self, !player, !caller, !activator)
local function resolveTargets( name, job )
	if name == "!self" then return { ent:uid() } end
	if name == "!player" then
		local controller = entities.controller()
		return controller:uid() and { controller:uid() } or nil
	end
	if name == "!caller" then return job.caller and { job.caller } or nil end
	if name == "!activator" then return job.activator and { job.activator } or nil end

	if string.find(name, "*", 1, true) then
		local pattern = "^" .. string.gsub(string.gsub(name, "[%^%$%(%)%%%.%[%]%+%-%?]", "%%%0"), "%*", ".*") .. "$"
		local found = {}
		for tname, uids in pairs(_G.IOTargets) do
			if string.find(tname, pattern) then
				for _, uid in ipairs(uids) do table.insert(found, uid) end
			end
		end
		return #found > 0 and found or nil
	end
	return _G.IOTargets[tostring(name)]
end

ent:addHook("io:Input.%UID%", function(payload)
	local input = payload.input
	local param = payload.parameter

	-- kill
	if input == "Kill" or input == "KillHierarchy" then
		entities.destroy(ent)
	-- the outputs that were told to wait are not to be fired
	elseif input == "CancelPending" then
		pendingOutputs = {}
	-- relays
	elseif input == "FireUser1" then
		ent:callHook("io:FireOutput.%UID%", { output = "OnUser1", activator = payload.activator })
	elseif input == "FireUser2" then
		ent:callHook("io:FireOutput.%UID%", { output = "OnUser2", activator = payload.activator })
	elseif input == "FireUser3" then
		ent:callHook("io:FireOutput.%UID%", { output = "OnUser3", activator = payload.activator })
	elseif input == "FireUser4" then
		ent:callHook("io:FireOutput.%UID%", { output = "OnUser4", activator = payload.activator })
	-- colors
	elseif input == "Alpha" then
		local alphaVal = tonumber(param) / 255.0
		if alphaVal then
			-- to-do: apply to instance / material
		end
	elseif input == "Color" then
		local r, g, b = param:match("(%d+) (%d+) (%d+)")
		-- to-do: apply to instance / material
	else
	   --print("I/O [(".. ent:uid() ..") " .. ent:name() .. "]: Received Input '" .. input .. "' with param '" .. tostring(param) .. "'")
	end
end )

-- no connections defined, bail early
local connections = metadata["connections"]
if not connections then ent:bind( "pack", function() end ) return end -- (no outputs: it holds nothing, which it says before it goes: see uf/engine/record/entity.h)

-- define connections
local timer = Timer.new()
if not timer:running() then
	timer:start()
end
local timesFired = {}
for i = 1, #connections do
	timesFired[i] = 0
end

ent:bind("tick", function(self)
	local currentTime = timer:elapsed()

	-- the ones that are due, in the order they were queued (Source fires the outputs of a connection list in its order); what they cause is queued after them and goes next tick
	local due, waiting = {}, {}
	for _, job in ipairs(pendingOutputs) do
		if currentTime >= job.fireTime then table.insert(due, job) else table.insert(waiting, job) end
	end
	if #due == 0 then return end
	pendingOutputs = waiting

	for _, job in ipairs(due) do
		local targetUIDs = resolveTargets( job.target, job )
		if targetUIDs then
			for _, targetUID in ipairs(targetUIDs) do
				local targetEnt = entities.get(targetUID)
				if targetEnt:uid() then
					targetEnt:callHook("io:Input." .. targetUID, {
						input = job.input,
						parameter = job.parameter,
						caller = ent:uid(),
						activator = job.activator
					})
				end
			end
		elseif currentTime >= job.fireTime + PATIENCE then
			print("I/O Warning: Targetname '" .. tostring(job.target) .. "' not found!")
		else
			table.insert(pendingOutputs, job) -- (not there yet)
		end
	end
end)

ent:addHook("io:FireOutput.%UID%", function(payload)
	local output = payload.output

	for i = 1, #connections do
		local conn = connections[i]

		if conn.output == output then
			local limit = conn.times or -1

			if limit == -1 or timesFired[i] < limit then
				timesFired[i] = timesFired[i] + 1

				local delay = conn.delay or 0.0
				-- a connection that gives no parameter passes on the one the output has (the value a counter reports, say)
				local parameter = conn.parameter
				if parameter == nil or tostring(parameter) == "" then parameter = payload.parameter end

				table.insert(pendingOutputs, {
					fireTime = timer:elapsed() + delay,
					target = conn.target,
					input = conn.input,
					parameter = parameter,
					activator = payload.activator,
					caller = payload.caller or ent:uid() -- (what `!caller` names: the one that fired it)
				})
			end
		end
	end
end)

ent:addHook("entity:Destroy.%UID%", function()
	if targetname then
		local tname = targetname
		if _G.IOTargets[tname] then
			for i, id in ipairs(_G.IOTargets[tname]) do
				if id == ent:uid() then
					table.remove(_G.IOTargets[tname], i)
					break
				end
			end
		end
	end
end)

-- a use of what has no script that says its own (a door: OnUse; a button: OnPressed, OnIn, ...), so they are not fired twice
local ownUse = metadata["door"] ~= nil or metadataValve["classname"] == "func_button"
ent:addHook("entity:Use.%UID%", function(payload)
	if payload.user == ent:uid() then return end
	ent:callHook("io:FireOutput.%UID%", { output = "OnPlayerUse", activator = payload.user })
	if ownUse then return end
	ent:callHook("io:FireOutput.%UID%", { output = "OnUse", activator = payload.user })
	ent:callHook("io:FireOutput.%UID%", { output = "OnPressed", activator = payload.user })
	ent:callHook("io:FireOutput.%UID%", { output = "OnIn", activator = payload.user })
end)

-- what a record keeps of it (see uf/engine/record/entity.h): how many times each of its outputs has fired, so that one that fires once does not again. An output that is waiting (it has a delay, or its target is not there yet) is not said, and is not let go of
ent:bind( "pack", function()
	if #pendingOutputs > 0 then return { cannot = function() end } end
	local any = false
	for i = 1, #timesFired do if timesFired[i] ~= 0 then any = true end end
	if not any then return nil end
	local fired = {}
	for i = 1, #timesFired do fired[i] = timesFired[i] end
	return { fired = fired }
end, { unpack = function(t)
	if not t or not t.fired then return end
	for i = 1, #t.fired do timesFired[i] = t.fired[i] end
end } )
