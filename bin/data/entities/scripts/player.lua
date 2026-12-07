local ent = ent
local scene = entities.currentScene()
local graph = scene:getComponent("Graph")
local physicsBody = ent:getComponent("PhysicsBody")
local metadataJson = ent:getComponent("Metadata")
local camera = ent:getComponent("Camera")
local cameraMetadata = ent:getComponent("PlayerCameraBehavior::Metadata")
local moveStates = ent:getComponent("PlayerMovementBehavior::Metadata")
local fixedCamera = cameraMetadata and cameraMetadata.fixed or false

-- setup all timers
local timers = {
	holp = Timer.new(),
	flashlight = Timer.new(),
	physcannon = Timer.new()
}
if not timers.holp:running() then timers.holp:start(); end
if not timers.flashlight:running() then timers.flashlight:start(); end
if not timers.physcannon:running() then timers.physcannon:start(); end

-- setup held object locals
local heldObject = {
	uid = 0,
	distance = 0,
	smoothSpeed = 4,
	scrollSpeed = 32,
	momentum = Vector3f(0,0,0),
	rotate = false,
}

-- setup light
local light = { entity = nil }
for k, v in pairs(ent:getChildren()) do
	if type(v) == "table" and v:name() == "Light" then light.entity = v end
end
if light.entity == nil then
	light.entity = ent:loadChild("ent://playerLight.json",true)
end

light.metadata = light.entity:getComponent("LightBehavior::Metadata")
light.transform = light.entity:getComponent("Transform")
light.power = light.metadata.power
light.metadata.power = 0

-- UI sound helpers
local playUiSound = function( key, loop )
	ent:callHook("sound:Emit.%UID%", {
		filename = string.resolveURI("/ui/" .. key .. ".ogg"),
		spatial = true, streamed = true, volume = "sfx", loop = loop or false
	}, 0)
end

local pullDistance = 24

local function tickFlashlight( transform, axes, inputState )
	if light.enabled then
		-- a spot lights a cone about its forward, from its apex: at the eye, a little to the right and down (a lamp held in the hand, not a bulb in the head), pointing where the camera does
		light.transform.position = transform.position + axes.forward * 0.1 + axes.right * 0.15 - axes.up * 0.15
		light.transform.orientation = transform.orientation
	end

	-- Flashlight uses 'F' key (we can keep this manual since it's game-specific, or add it to C++ input state)
	if timers.flashlight:elapsed() > 0.5 and inputs.key("F") then
		timers.flashlight:reset()
		light.enabled = (light.metadata.power ~= light.power)
		light.metadata.power = light.enabled and light.power or 0
		playUiSound("flashlight")
	end
end

local function tickGravGun( transform, axes, inputState )
	local mouse1 = inputs.key("Mouse1") or inputs.key("L_TRIGGER")
	local mouse2 = inputs.key("Mouse2") or inputs.key("R_TRIGGER")
	local mouse3 = inputs.key("Mouse3")
	local wheel = inputs.analog("MouseWheel")

	if heldObject.uid == 0 then
		if mouse2 then
			local prop, depth = physicsBody:rayCast( transform.position, axes.forward * pullDistance )
			if depth >= 0 and prop and not string.matched( prop:name(), "/^worldspawn/" ) then
				local propPhysics = prop:getComponent("PhysicsBody")
				local distanceSquared = (prop:getComponent("Transform").position - transform.position):magnitude()
				propPhysics:applyImpulse( axes.forward * -propPhysics:getMass() * 500 / distanceSquared )

				if timers.physcannon:elapsed() > 1.0 then
					timers.physcannon:reset()
					playUiSound("phys_tooHeavy")
				end
			end
		end
	else
		-- Held object logic (unchanged from your original, just cleaner scope)
		if wheel ~= 0 then heldObject.distance = heldObject.distance + (wheel / 120 * heldObject.scrollSpeed) * time.delta() end
		if mouse3 then heldObject.rotate = not heldObject.rotate end

		local prop = entities.get( heldObject.uid )
		local propTransform = prop:getComponent("Transform")
		local propPhysics = prop:getComponent("PhysicsBody")

		if mouse1 and timers.physcannon:elapsed() > 0.5 then
			timers.physcannon:reset()
			heldObject.uid = 0
			propPhysics:enableGravity(true)
			propPhysics:applyImpulse( axes.forward * propPhysics:getMass() * 50 )
			playUiSound("phys_launch"..math.random(1,4))
		else
			if heldObject.rotate then propTransform.orientation = camera:getTransform():flatten().orientation end

			local target = transform.position + (axes.forward * heldObject.distance)
			local offset = target - propTransform:flatten().position
			propPhysics:applyImpulse((offset * 15.0 + propPhysics:getVelocity() * -2.0) * propPhysics:getMass() * time.delta())
		end
	end
end

-- Source's own sounds for what the player does at a ladder and in water, by the names the game gives them (a sound script: `Ladder.StepLeft`, `Player.Swim`, in the game's archives' scripts/sounds/*.txt, which say the
-- waves to choose from, how loud and how high). What plays when is what Source's movement does (the SDK's CGameMovement and CBasePlayer::UpdateStepSound, in baseplayer_shared.cpp): the units here are metres, a
-- Source unit is 0.0254 of one
local soundScriptFiles = nil
local soundScriptTexts = {}
local soundScriptEntries = {}
local soundScriptLast = {}

local function soundScriptText( file )
	local text = soundScriptTexts[file]
	if text == nil then
		text = "\n" .. io.read( "valve://" .. file )
		soundScriptTexts[file] = text
	end
	return text
end

local function soundScriptRange( body, key, default, names )
	local value = string.match( body, '"' .. key .. '"%s+"([^"]+)"' )
	if not value then return { default, default } end
	for word, number in pairs( names ) do if string.find( value, word, 1, true ) then return { number, number } end end
	local low, high = string.match( value, "(-?[%d%.]+)%s*,%s*(-?[%d%.]+)" )
	if low then return { tonumber( low ), tonumber( high ) } end
	local one = tonumber( value )
	return { one or default, one or default }
end

-- the entry of a sound script by its name, in the first of the game's script files that has it: its waves, volume (0 to 1) and pitch (100 is as it was recorded)
local function findSoundScript( name )
	if soundScriptEntries[name] ~= nil then return soundScriptEntries[name] or nil end
	if not soundScriptFiles then
		-- (the game's own manifest names its script files, and which one it is is the game's that is mounted: the HL2 ones are named too, for a game that has none of the sounds of its own, and what is not there is left out)
		local candidates = { "scripts/game_sounds_physics.txt", "scripts/game_sounds_player.txt", "scripts/game_sounds_world.txt", "scripts/sounds/hl2_game_sounds_player.txt", "scripts/sounds/hl2_game_sounds_physics.txt", "scripts/sounds/hl2_game_sounds_world.txt" }
		if io.exists( "valve://scripts/game_sounds_manifest.txt" ) then
			for file in string.gmatch( io.read( "valve://scripts/game_sounds_manifest.txt" ), '"precache_file"%s+"([^"]+)"' ) do
				if string.find( file, "game_sounds", 1, true ) then candidates[#candidates + 1] = file end
			end
		end
		soundScriptFiles = {}
		local seen = {}
		for _, file in ipairs( candidates ) do
			if not seen[file] and io.exists( "valve://" .. file ) then soundScriptFiles[#soundScriptFiles + 1] = file end
			seen[file] = true
		end
	end
	for _, file in ipairs( soundScriptFiles ) do
		local text = soundScriptText( file )
		local first, open = string.find( text, '[\r\n]"' .. string.gsub( name, "%p", "%%%0" ) .. '"%s*{' )
		if first then
			-- (a rndwave has braces of its own: the entry ends at the one that closes the first)
			local depth, at = 0, open
			while at <= #text do
				local c = string.sub( text, at, at )
				if c == "{" then depth = depth + 1 elseif c == "}" then depth = depth - 1; if depth == 0 then break end end
				at = at + 1
			end
			local body = string.sub( text, open, at )
			local entry = { waves = {} }
			for wave in string.gmatch( body, '"wave"%s+"([^"]+)"' ) do
				entry.waves[#entry.waves + 1] = string.gsub( wave, "^[%*#@<>%^%)%(%$%?!~%%]+", "" ) -- (what a script puts before a name to say how it is played)
			end
			entry.volume = soundScriptRange( body, "volume", 1.0, { VOL_NORM = 1.0 } )
			entry.pitch = soundScriptRange( body, "pitch", 100, { PITCH_NORM = 100, PITCH_LOW = 95, PITCH_HIGH = 120 } )
			soundScriptEntries[name] = entry
			return entry
		end
	end
	soundScriptEntries[name] = false
	return nil
end

-- plays a sound of a script (one of its waves, not the one that played last, at a pitch and a volume in the ranges that it says: `volume` is what the caller says when it is not the script's, as a footstep's is)
local function playSoundScript( name, volume, loop )
	local entry = findSoundScript( name )
	if not entry or #entry.waves == 0 then return nil end
	local index = math.random( #entry.waves )
	if #entry.waves > 1 and index == soundScriptLast[name] then index = index % #entry.waves + 1 end
	soundScriptLast[name] = index
	local filename = string.resolveURI( "valve://sound/" .. entry.waves[index], metadataJson["system"]["root"] )
	ent:callHook("sound:Emit.%UID%", {
		filename = filename,
		spatial = not loop,
		streamed = false,
		unique = loop or false,
		volume = volume or ( entry.volume[1] + math.random() * ( entry.volume[2] - entry.volume[1] ) ),
		pitch = ( entry.pitch[1] + math.random() * ( entry.pitch[2] - entry.pitch[1] ) ) / 100,
		loop = loop or false
	}, 0)
	return filename
end

-- a ladder: Ladder.StepRight as it is taken hold of (CFuncLadder::PlayerGotOn), and while it moves along it, faster than 60 units a second, a step each 350 ms and 100 more on a ladder, alternating
-- Ladder.StepLeft and Ladder.StepRight at 0.5 of their volume (UpdateStepSound). Returns whether the player is on one: what it walks on is not walked on
local ladderStepTimer = 0.0
local ladderStepLeft = false
local wasClimbing = false
local function tickLadderSteps()
	local climbing = moveStates.climbing
	if climbing and not wasClimbing then playSoundScript( "Ladder.StepRight" ) end
	wasClimbing = climbing
	if not climbing then ladderStepTimer = 0.0; return false end
	ladderStepTimer = ladderStepTimer - time.delta()
	if ladderStepTimer > 0.0 then return true end
	if physicsBody:getVelocity():norm() < 60 * 0.0254 then return true end
	playSoundScript( ladderStepLeft and "Ladder.StepLeft" or "Ladder.StepRight", 0.5 )
	ladderStepLeft = not ladderStepLeft
	ladderStepTimer = 0.45
	return true
end

-- water, by how much of the body is in it (the physics world's: Source's levels are a point just over the feet, the middle of the hull, and the eyes at 64 of 72 units): 0 not, 1 the feet, 2 the waist, 3 the eyes
local waterLevel = 0
local inWater = false      -- (FL_INWATER)
local swimSoundTimer = 0.0
local airTime = 0.0
local underwaterSound = nil
local function tickWater( inputState )
	local submerged = physicsBody:getSubmerged()
	-- (a body that floats with its head out is at 0.85, and bobs: the levels above the feet are left only a little past where they are entered, or the eyes would go in and out of the water and its sound with them)
	local level = 0
	for i, from in ipairs( { 0.01, 0.5, 0.89 } ) do
		if submerged >= from + ( i == 1 and 0.0 or ( waterLevel >= i and -0.02 or 0.02 ) ) then level = i else break end
	end
	local dt = time.delta()
	swimSoundTimer = math.max( 0.0, swimSoundTimer - dt )
	if not moveStates.noclipped then
		-- (CGameMovement::FullWalkMove) Player.Swim as it goes into water and as it comes out of it altogether
		if ( waterLevel == 0 ) ~= ( level == 0 ) then playSoundScript( "Player.Swim" ) end
		-- (CheckJumpButton) a jump with the waist in water is a stroke, at most once a second
		if level >= 2 and inputState.jump and swimSoundTimer <= 0.0 then
			swimSoundTimer = 1.0
			playSoundScript( "Player.Swim" )
		end
		-- (CBasePlayer::UpdateUnderwaterState) Player.Wade as it wades in and as it wades out, not with the eyes under
		if level ~= 3 then
			if level == 0 then
				if inWater then playSoundScript( "Player.Wade" ); inWater = false end
			elseif not inWater then
				playSoundScript( "Player.Wade" )
				inWater = true
			end
		end
		-- (the client's SetPlayerUnderwater) Player.AmbientUnderWater is a loop while the eyes are under, and the breath it took is let out as they come up after twelve seconds (m_AirFinished: Player.DrownStart)
		if level == 3 then
			airTime = airTime + dt
			if not underwaterSound then underwaterSound = playSoundScript( "Player.AmbientUnderWater", nil, true ) or false end
		elseif waterLevel == 3 then
			if underwaterSound then ent:callHook("sound:Stop.%UID%", { filename = underwaterSound }, 0) end
			underwaterSound = nil
			if airTime > 12.0 then playSoundScript( "Player.DrownStart" ) end
			airTime = 0.0
		end
	end
	waterLevel = level
end

local footstepTimer = 0.0
local waterStepLeft = false
local surfaceTypes = {
	"chainlink",
	"concrete",
	"dirt",
	"duct",
	"grass",
	"gravel",
	"hardboot_generic",
	"ladder",
	"metal",
	"metalgrate",
	"mud",
	"sand",
	"slosh",
	"snow",
	"softshoe_generic",
	"tile",
	"wade",
	"wood",
	"woodpanel"
}

local playFootstepSound = function( surface, isCrouching )
	local variant = math.random(1, 4)
	local path = "valve://sound/player/footsteps/" .. surface .. tostring(variant) .. ".wav"
	local pitch = 0.95 + (math.random() * 0.10)
	local vol = 1.0
	
	if isCrouching then vol = 0.5 end

	ent:callHook("sound:Emit.%UID%", {
		filename = string.resolveURI(path, metadataJson["system"]["root"]),
		spatial = true,
		streamed = false,
		volume = vol,
		pitch = pitch,
		loop = false
	}, 0)
end

local function getFloorSurface()
	local surface = "concrete"
	local collisionEvents = physicsBody:getCollisionEvents()
	for i, event in ipairs( collisionEvents ) do
		if event.normal.y <= -0.7 then
			local packedID = event.featureA or event.featureB
			local other = event.a == ent and event.a or event.b
			local collider = other:getCollider()

			if packedID ~= nil and collider.type == ShapeType.MESH then
				local mesh = collider:asMesh()
				local viewID, triID = mesh:unpackID( packedID )
				local drawCommand = mesh:fetchDrawCommand( viewID )
				local instance = graph:getInstance( drawCommand.instanceID )
				local materialName = string.lower( graph:getMaterialName( instance.materialID ) )

				for _, key in ipairs(surfaceTypes) do
					if string.find(materialName, key) then
						return key
					end
				end
			end
			break
		end
	end
	return surface
end

local airTime = 0.0

local tickFootsteps = function( inputState )
	local isWalking = moveStates.walking
	local isRunning = moveStates.running
	local isCrouching = moveStates.crouching
	local isFloored = moveStates.floored
	local isNoclipped = moveStates.noclipped

	tickWater( inputState )
	if tickLadderSteps() then
		wasFloored = isFloored
		footstepTimer = 0.0
		airTime = 0.0
		return
	end

	if not isNoclipped then
		if not isFloored then
			airTime = airTime + time.delta()
		end

		if isFloored and not wasFloored then
			if airTime > 0.15 then
				playFootstepSound( getFloorSurface(), isCrouching )
				footstepTimer = isRunning and 0.3 or 0.45
			end
			airTime = 0.0
		end

		if not isFloored and wasFloored and inputState.jump then
			playFootstepSound( getFloorSurface(), isCrouching )
		end
	end
	wasFloored = isFloored

	if not isWalking or isNoclipped then
		footstepTimer = 0.0
		return
	end

	footstepTimer = footstepTimer - time.delta()

	if not isFloored then return end

	if footstepTimer > 0.0 then return end

	-- in water what is stepped in is the water (UpdateStepSound): at the waist Wade.Step at 0.65 every 600 ms, at the feet Water.Step at 0.2 (0.5 running: from 220 units a second) every 400 ms (300 running); the
	-- step is 100 ms longer and 0.65 as loud ducking, and it is heard from 90 units a second (60 ducking)
	if waterLevel == 1 or waterLevel == 2 then
		if physicsBody:getVelocity():norm() < ( isCrouching and 60 or 90 ) * 0.0254 then return end
		local fast = physicsBody:getVelocity():norm() >= 220 * 0.0254
		local wade = waterLevel == 2
		playSoundScript( ( wade and "Wade" or "Water" ) .. ( waterStepLeft and ".StepLeft" or ".StepRight" ), ( wade and 0.65 or ( fast and 0.5 or 0.2 ) ) * ( isCrouching and 0.65 or 1.0 ) )
		waterStepLeft = not waterStepLeft
		footstepTimer = ( wade and 0.6 or ( fast and 0.3 or 0.4 ) ) + ( isCrouching and 0.1 or 0.0 )
		return
	end

	playFootstepSound( getFloorSurface(), isCrouching )

	if isRunning then
		footstepTimer = 0.3
	elseif isCrouching then
		footstepTimer = 0.6
	else
		footstepTimer = 0.45
	end
end

ent:addHook( "entity:Use.%UID%", function( payload )
	if payload.user ~= ent:uid() then return end
	if moveStates.climbing or moveStates.mounting > 0.0 then return end -- (`use` took hold of a ladder, or let go of one: it is that, and not a use of what is in front of it)

	print( "Use:", entities.get( payload.uid ) )

	local validUse = false
	if heldObject.uid == 0 and payload.depth > 0 then
		local prop = entities.get( payload.uid )
		if prop:getComponent("Metadata")["holdable"] then
			validUse = true
			heldObject.uid = payload.uid
			heldObject.distance = (ent:getComponent("Transform").position - prop:getComponent("Transform"):flatten().position):norm()
			prop:getComponent("PhysicsBody"):enableGravity(false)
		else
			validUse = not string.matched( prop:name(), "/^worldspawn/" )
		end
	elseif heldObject.uid ~= 0 then
		validUse = true
		local prop = entities.get( heldObject.uid )
		prop:getComponent("PhysicsBody"):enableGravity(true)
		heldObject.uid = 0
	end
	playUiSound(validUse and "select" or "deny")
end )

-- on tick
ent:bind( "tick", function(self)
	local inputs = ent:getComponent("PlayerInputBehavior::Metadata")
	if not inputs or not inputs.control then return end

	local flattenedTransform = fixedCamera and ent:getComponent("Transform"):flatten() or camera:getTransform():flatten()
	local axes = flattenedTransform:axes()

	-- update flashlight
	tickFlashlight( flattenedTransform, axes, inputs )
	
	-- update HOLP
	tickGravGun( flattenedTransform, axes, inputs )

	-- play footsteps
	tickFootsteps( inputs )
end )