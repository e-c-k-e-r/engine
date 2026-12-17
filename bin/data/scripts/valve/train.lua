-- a train along its track, as Source's trains.cpp has it: a func_tracktrain along its path_tracks is put on its first one, `height` above it, and goes
-- at `speed` (at most `startspeed`), turned to face along the track (`orientationtype`: 0 never, 1 toward a point `wheels` ahead on the track, 2 and 3
-- blending the tracks' own ways, 3 eased; `bank` leans it into turns), the tracks' speeds blended (`velocitytype`), their flags (disabled, teleport,
-- disable train, branch reverse) and alternate paths followed, each one's OnPass fired as it passes it; a func_train goes along its path_corners at its
-- `speed`, unturned. Its inputs are below
local ent = ent
local metadata = ent:getComponent("Metadata")
local valve = metadata["valve"] or {}

local UNIT = tonumber(valve["metersPerUnit"]) or 0.0254 -- (the loader says; the default is the one it has)

local transform = ent:getComponent("Transform")
local physicsBody = ent:getComponent("PhysicsBody")

local tracked = ent:name() == "func_tracktrain"
-- (bits by arithmetic: this Lua has no bitwise operators)
local function has( bits, bit ) return math.floor( bits / bit ) % 2 == 1 end
local NO_PITCH, NO_CONTROL, FIXED = 1, 2, 16 -- the train's spawnflags
local DISABLED, BRANCH_REVERSE, DISABLE_TRAIN, TELEPORT = 1, 4, 8, 16 -- a path_track's
local PLAYER, NPC = 4, 8 -- collider categories (pod::Collider)
local flags = tonumber(valve["spawnflags"]) or 0

-- its speeds (metres a second): `speed` the one it starts at (its sign the way it goes), `startspeed` the most it is asked for (else `speed`, else 100)
local initial = tonumber(valve["speed"]) or 0.0
local most, speed, dir
if tracked then
	most = tonumber(valve["startspeed"]) or 0.0
	if most == 0 then most = initial ~= 0 and math.abs(initial) or 100.0 end
	most = most * UNIT
	speed = math.abs(initial) * UNIT
	dir = initial < 0 and -1 or 1
else
	most = (tonumber(valve["speed"]) or 200.0) * UNIT
	speed = most
	dir = 1
end
local oldSpeed = 0.0 -- (what Resume goes back to: the speed it was stopped at)
local height = tracked and (tonumber(valve["height"]) or 0.0) * UNIT or 0.0
local wheels = tonumber(valve["wheels"]) or 0.0
if wheels <= 0 then wheels = 100.0 end
wheels = wheels * UNIT
local orientationType = tracked and (tonumber(valve["orientationtype"]) or 1) or 0
local velocityType = tracked and (tonumber(valve["velocitytype"]) or 0) or 0
local bank = tonumber(valve["bank"]) or 0.0 -- (degrees)

-- its track, read once every entity is there (from its first tick until its first track is found): each named path_track (path_corner) and its links
local byName, nodes = {}, {}
local function parseAngles( text )
	local out = {}
	for v in string.gmatch( tostring(text or ""), "[-%d%.eE+]+" ) do out[#out + 1] = tonumber(v) or 0 end
	return out[1] or 0, out[2] or 0, out[3] or 0
end
local function readTrack()
	local found = {}
	-- (`entities.all()` is a container of userdata that ipairs does not take here: an index loop does)
	local all = entities.all()
	for i = 1, #all do
		local e = all[i]
		if e:name() == "path_track" or e:name() == "path_corner" then
			local v = e:getComponent("Metadata")["valve"] or {}
			local name = v["targetname"]
			if type(name) == "string" and name ~= "" and not byName[name] then
				local pitch, yaw = parseAngles( v["angles"] )
				local node = { ent = e, uid = e:uid(), name = name, position = e:getComponent("Transform").position, target = v["target"], altpath = v["altpath"],
					flags = tonumber(v["spawnflags"]) or 0, speed = math.abs( tonumber(v["speed"]) or 0.0 ) * UNIT, orientation = tonumber(v["orientationtype"]) or 1,
					pitch = pitch, yaw = yaw, alternate = false }
				byName[name] = node
				nodes[#nodes + 1] = node
				found[#found + 1] = node
			end
		end
	end
	for _, node in ipairs(nodes) do
		node.next = byName[node.target]
		node.alt = byName[node.altpath]
		if node.next and not node.next.prev then node.next.prev = node end
	end
	-- a track's inputs: its path on and off (a disabled one is the end of the line), its alternate path taken or not
	for _, node in ipairs(found) do
		ent:addHook( "io:Input." .. node.uid, function( payload )
			local input = payload.input
			if input == "EnablePath" then if has( node.flags, DISABLED ) then node.flags = node.flags - DISABLED end
			elseif input == "DisablePath" then if not has( node.flags, DISABLED ) then node.flags = node.flags + DISABLED end
			elseif input == "TogglePath" then node.flags = node.flags + ( has( node.flags, DISABLED ) and -DISABLED or DISABLED )
			elseif input == "EnableAlternatePath" then node.alternate = node.alt ~= nil
			elseif input == "DisableAlternatePath" then node.alternate = false
			elseif input == "ToggleAlternatePath" then node.alternate = node.alt ~= nil and not node.alternate
			end
		end )
	end
end
-- the track on from a node, either way (a branch-reverse track's alternate is the way back)
local function nextOf( node, way )
	if not node then return nil end
	local reverse = has( node.flags, BRANCH_REVERSE )
	if way > 0 then return ( node.alternate and node.alt and not reverse ) and node.alt or node.next end
	return ( node.alternate and node.alt and reverse ) and node.alt or node.prev
end

-- where it is on its track: the point `p` (its origin less its height) between the track it last passed and the one it goes to, the way it goes
local p = transform.position
local from, to = nil, nil
local placed, tries = false, 0
local roll = 0.0
local lastYaw = nil
local moved = false

local function length( v ) return math.sqrt( v.x * v.x + v.y * v.y + v.z * v.z ) end
local atan2 = math.atan2 or math.atan
-- Source's angles of a way (engine axes; Source's x is the engine's z, its y the engine's -x): pitch down positive, yaw from Source's x toward its y
local function anglesOf( face )
	return math.deg( atan2( -face.y, math.sqrt( face.x * face.x + face.z * face.z ) ) ), math.deg( atan2( -face.x, face.z ) )
end
-- the turn of those angles (and a roll about its own forward), for a model made facing Source's x
local function turnOf( pitch, yaw, r )
	return Quaternion.axisAngle( Vector3f(0, 1, 0), -math.rad(yaw) ) * Quaternion.axisAngle( Vector3f(1, 0, 0), math.rad(pitch) ) * Quaternion.axisAngle( Vector3f(0, 0, 1), -math.rad(r or 0) )
end
-- a track's own way (path_track's GetOrientation): its angles when it says to face them, else toward the next track the way it goes (at the end, from the last)
local function orientationOf( node, way )
	if node.orientation == 2 then return node.pitch, node.yaw end
	local after = nextOf( node, way )
	if after then return anglesOf( after.position - node.position ) end
	local before = nextOf( node, -way )
	if before then return anglesOf( node.position - before.position ) end
	return 0, 0
end
-- the point `distance` on along the track from where it is, the way it goes (the last stretch straight on past the end; disabled tracks are passed)
local function ahead( distance )
	local at, node, last = p, to, from
	for _ = 1, 64 do
		if not node then break end
		local d = node.position - at
		local len = length( d )
		if len >= distance and len > 0 then return at + d / len * distance end
		distance = distance - len
		at = node.position
		local after = nextOf( node, dir )
		if not after then
			local back = last and ( node.position - last.position ) or nil
			if back and length( back ) > 0 then return at + back / length( back ) * distance end
			return nil
		end
		last, node = node, after
	end
	return nil
end

-- what it fires: a track's output (the train its activator)
local function fire( node, output )
	node.ent:callHook( "io:FireOutput." .. node.uid, { output = output, activator = ent:uid() } )
end
-- turned to face along the track, at once (as Source does each tick)
local function face( dt )
	if not tracked or has( flags, FIXED ) or orientationType == 0 then return end
	local pitch, yaw
	if orientationType == 2 or orientationType == 3 then
		if not from then return end
		local p0, y0 = orientationOf( from, dir )
		local p1, y1 = p0, y0
		if to then p1, y1 = orientationOf( to, dir ) end
		local span = to and length( to.position - from.position ) or 0
		local t = span > 0 and math.min( 1.0, length( p - from.position ) / span ) or 0
		if orientationType == 3 then t = t * t * ( 3 - 2 * t ) end
		local q = turnOf( has( flags, NO_PITCH ) and 0 or p0, y0 ):slerp( turnOf( has( flags, NO_PITCH ) and 0 or p1, y1 ), t )
		pitch, yaw = anglesOf( q:rotate( Vector3f(0, 0, 1) ) )
	else
		local front = ahead( wheels )
		if not front then return end
		local way = ( front - p ) * dir
		if way.x == 0 and way.z == 0 then return end
		pitch, yaw = anglesOf( way )
	end
	if has( flags, NO_PITCH ) then pitch = 0 end
	-- leaning into a turn of more than 5 degrees a second, up to `bank` (about a second to get there), back upright faster
	if bank ~= 0 and dt and dt > 0 and lastYaw then
		local turning = ( ( yaw - lastYaw + 180 ) % 360 - 180 ) / dt
		local function toward( target, rate ) return math.max( -rate, math.min( rate, target - roll ) ) end
		if turning < -5 then roll = roll + toward( -bank, 2 * math.abs( bank ) ) * dt
		elseif turning > 5 then roll = roll + toward( bank, 2 * math.abs( bank ) ) * dt
		else roll = roll + 4 * toward( 0, 4 * math.abs( bank ) ) * dt end
	end
	lastYaw = yaw
	transform.orientation = turnOf( pitch, yaw, roll )
end

local function start()
	ent:callHook( "io:FireOutput.%UID%", { output = "OnStart", activator = ent:uid() } )
	-- (stopped at the end of the line: on from there, if the way on is open now)
	if not to and from then
		local after = nextOf( from, dir )
		if after and not has( after.flags, DISABLED ) then to = after end
	end
end
local function setSpeed( value )
	local was = speed
	speed = math.abs( value )
	if was == 0 and speed > 0 then start()
	elseif was > 0 and speed == 0 then oldSpeed = speed end -- (as Source's Stop after its speed is 0: a Resume then does nothing)
end
local function reverse()
	dir = -dir
	from, to = to, from
	lastYaw = nil
end
-- at a track: its OnPass, its speed (a train the player does not drive takes it), whether it takes the player's control, and a teleport to the one after
local function arrive( node )
	fire( node, "OnPass" )
	if has( node.flags, DISABLE_TRAIN ) and not has( flags, NO_CONTROL ) then flags = flags + NO_CONTROL end
	if tracked and has( flags, NO_CONTROL ) and node.speed > 0 then setSpeed( node.speed ) end
end
local function teleport( node )
	p = node.position
	from, to = node, nextOf( node, dir )
	transform.position = p + Vector3f(0, height, 0)
	if tracked and not has( flags, FIXED ) then
		local pitch, yaw = orientationOf( node, dir )
		transform.orientation = turnOf( has( flags, NO_PITCH ) and 0 or pitch, yaw, 0 )
		roll, lastYaw = 0.0, nil
	end
	fire( node, "OnTeleport" )
end
-- put on its first track (a func_tracktrain: facing along it unless its orientation is fixed; a func_train goes there from where it is)
local function place()
	readTrack()
	local first = byName[valve["target"]]
	tries = tries + 1
	placed = first ~= nil or tries >= 120 -- (not there yet: again the next tick, for a couple of seconds)
	if not first then return end
	if not tracked then p = transform.position; to = first; return end
	p = first.position
	from, to = first, nextOf( first, dir )
	transform.position = p + Vector3f(0, height, 0)
	if not has( flags, FIXED ) then
		local front = ahead( wheels )
		if front and ( front.x ~= p.x or front.z ~= p.z ) then
			local pitch, yaw = anglesOf( ( front - p ) * dir )
			transform.orientation = turnOf( has( flags, NO_PITCH ) and 0 or pitch, yaw, 0 )
		end
	end
	fire( first, "OnPass" )
end

ent:bind( "tick", function(self)
	if not placed then place() end
	if speed <= 0 or not to then return end
	local dt = time.delta()
	local before = transform.position

	-- its speed from the tracks' (blended from the last's to the next's, eased for 2)
	if velocityType ~= 0 and from and to then
		local a = from.speed > 0 and from.speed or speed
		local b = to.speed > 0 and to.speed or a
		local span = length( to.position - from.position )
		local t = span > 0 and math.min( 1.0, length( p - from.position ) / span ) or 1
		if velocityType == 2 then t = t * t * ( 3 - 2 * t ) end
		speed = a * ( 1 - t ) + b * t
	end

	local left = speed * dt
	for _ = 1, 64 do
		if left <= 0 or not to then break end
		local d = to.position - p
		local len = length( d )
		if len > left then
			p = p + d / len * left
			left = 0
		else
			p = to.position
			left = left - len
			local reached = to
			from = reached
			arrive( reached )
			to = nextOf( reached, dir )
			if to and has( to.flags, TELEPORT ) then teleport( to ) end
			-- the end of the line (no track on, or a disabled one): stopped on the last
			if not to or has( to.flags, DISABLED ) then
				to = nil
				oldSpeed = speed
				speed = 0
			end
		end
	end
	transform.position = p + Vector3f(0, height, 0)
	face( dt )
	moved = true

	-- carry the characters that ride on it (the body's box, a little wider and up to 2.5 m over it): their movement sets their velocity, which the
	-- train's (its move, as the physics has it) does not reach; what else rides it is carried by the physics
	local delta = transform.position - before
	if physicsBody:initialized() and length( delta ) > 0 then
		local box = physicsBody:bounds()
		local all = entities.all()
		for i = 1, #all do
			local e = all[i]
			if e:uid() ~= ent:uid() and e:hasComponent("PhysicsBody") then -- (getComponent would give each a body)
				local body = e:getComponent("PhysicsBody")
				local category = body:initialized() and body:getCollider().category or 0
				if has( category, PLAYER ) or has( category, NPC ) then
					local pos = body:getTransform().position
					local riding =
						pos.x >= box.min.x - 0.6 and pos.x <= box.max.x + 0.6 and
						pos.z >= box.min.z - 0.6 and pos.z <= box.max.z + 0.6 and
						pos.y >= box.min.y - 0.5 and pos.y <= box.max.y + 2.5
					if riding then
						local t = e:getComponent("Transform")
						t.position = t.position + delta
					end
				end
			end
		end
	end
end )

-- its inputs (Source's): going at its most (StartForward, StartBackward: that way), on and off (Toggle), stopped (Stop) and on again at that speed
-- (Resume), turned back (Reverse), how fast (SetSpeed: a share of its most; SetSpeedDir: the same, its sign the way; SetSpeedReal in units a second, at
-- most its most; SetSpeedDirAccel as SetSpeedDir, at once), put on a track (TeleportToPathTrack); a func_train's Start, Stop and Toggle
local function clamp( v, lo, hi ) return math.max( lo, math.min( hi, v ) ) end
ent:addHook( "io:Input.%UID%", function( payload )
	if not placed then place() end
	local input = payload.input
	local value = tonumber(payload.parameter) or 0.0
	if input == "Start" then setSpeed( most )
	elseif input == "StartForward" then if dir < 0 then reverse() end; setSpeed( most )
	elseif input == "StartBackward" then if dir > 0 then reverse() end; setSpeed( most )
	elseif input == "Toggle" then setSpeed( speed == 0 and most or 0 )
	elseif input == "Stop" then oldSpeed = speed; speed = 0
	elseif input == "Resume" then if oldSpeed > 0 then setSpeed( oldSpeed ) end
	elseif input == "Reverse" then reverse(); setSpeed( speed )
	elseif input == "SetSpeed" then setSpeed( clamp( value, 0, 1 ) * most )
	elseif input == "SetSpeedReal" then setSpeed( clamp( value * UNIT, 0, most ) )
	elseif input == "SetSpeedDir" or input == "SetSpeedDirAccel" then
		if ( value >= 0 ) ~= ( dir > 0 ) then reverse() end
		setSpeed( clamp( math.abs( value ), 0, 1 ) * most )
	elseif input == "TeleportToPathTrack" then
		local node = byName[tostring(payload.parameter or "")]
		if node then teleport( node ) end
	end
end )

-- what a record keeps of it (see uf/engine/record/entity.h): nothing while it has not moved; a train that has is not said, and is not let go of
ent:bind( "pack", function()
	if not moved then return nil end
	return { cannot = function() end }
end )
