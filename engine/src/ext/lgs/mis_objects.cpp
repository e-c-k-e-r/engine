#if UF_USE_LGS
#include "mis_internal.h"

namespace impl {
	// do not load these
	uf::stl::unordered_set<uf::stl::string> modelBlacklist = {
		"playbox.bin",
		"fx_particle.bin",
		"spark_.bin"
	};
	void loadObjects( pod::Graph& graph, impl::DarkContext& ctx ) {
		for ( auto objectID = 0; objectID < ctx.objects.size(); ++objectID ) {
			if ( !ctx.objects[objectID] ) continue; // inactive object
			if ( ctx.properties.position.count(objectID) == 0 ) continue; // no position bound

			auto nodeID = graph.nodes.size();			
			auto& node = graph.nodes.emplace_back();
			auto& metadata = node.metadata["dark"];
			metadata["metersPerUnit"] = impl::darkToMeters; // (what a script that moves things by the file's units scales them by)

			// bind name
			uf::stl::string archetype = "Unknown";
			ctx.findInheritedProperty(objectID, ctx.archetypes, archetype);

			if ( ctx.customNames.count(objectID) ) {
				node.name = uf::stl::string(ctx.customNames.at(objectID).c_str());
			} else {
				if ( archetype != "Unknown" ) node.name = uf::stl::string(archetype.c_str());
				if ( node.name.empty()) node.name = FMT_FORMAT("object #{}", objectID);
			}
			
			// (a creature that is left in a pose, a corpse: it is turned by its heading only, the pose has the rest)
			PropertyCretPose cretPose = {};
			const bool hasCretPose = ctx.findInheritedProperty( objectID, ctx.properties.cretPose, cretPose ) && ( cretPose.type == 0 || cretPose.type == 1 ) && cretPose.motion[0] != 0;
			const bool hasSaved = ctx.creatures.count( objectID ) > 0;
			const bool hasPose = hasCretPose || hasSaved;
			const float physicalScale = hasCretPose && cretPose.scale > 0.0f ? cretPose.scale : 1.0f; // (what a pose says of the size of the creature's physics model: its radius, not the mesh's)

			// bind position
			PropertyPosition position = ctx.properties.position.at(objectID); {
				// intentionally out of order so the struct can stay in the same order
				// auto facing = pod::Vector3f{ position.heading, position.bank, position.pitch } * -M_PI / 32768.0f;
				auto facing = pod::Vector3f{ position.facing[0], position.facing[2], position.facing[1] } * -M_PI / 32768.0f;
				if ( hasPose ) facing.x = facing.z = 0.0f;

				auto qPitch   = uf::quaternion::axisAngle(pod::Vector3f{1.0f, 0.0f, 0.0f}, facing.x);
				auto qHeading = uf::quaternion::axisAngle(pod::Vector3f{0.0f, 1.0f, 0.0f}, facing.y);
				auto qBank	  = uf::quaternion::axisAngle(pod::Vector3f{0.0f, 0.0f, 1.0f}, facing.z);

				node.transform.position = impl::convertPos_NewDark( position.position );
				node.transform.orientation = uf::quaternion::multiply(qHeading, uf::quaternion::multiply(qBank, qPitch));
			}

			// bind scale (the model's, along the object's own x, y, z: ours are x, z, y)
			pod::Vector3f modelScale;
			if ( ctx.findInheritedProperty( objectID, ctx.properties.scale, modelScale ) && modelScale.x != 0.0f && modelScale.y != 0.0f && modelScale.z != 0.0f ) {
				node.transform.scale = { modelScale.x, modelScale.z, modelScale.y };
			}

			// bind parent
			size_t parentNodeID = -1;
			for ( const auto& room : ctx.rooms ) {
				if ( room.contains( position.position ) ) {
					if ( ctx.roomNodes.count(room.roomId)) {
						parentNodeID = ctx.roomNodes.at(room.roomId);
						break;
					}
				}
			}

			if ( parentNodeID != -1 ) {
				node.metadata["debug"]["parent node transforms"] = false;

				graph.nodes[parentNodeID].children.emplace_back(nodeID);
			} else {
				graph.root.children.emplace_back(nodeID);
			}

			// bind model
			uf::stl::string modelName, meshPath;
			if ( ctx.findInheritedProperty( objectID, ctx.modelNames, modelName ) && !modelName.empty() ) {
				uf::stl::string model = uf::stl::string(modelName.c_str());
				std::transform( model.begin(), model.end(), model.begin(), ::tolower );

				if ( !model.ends_with(".bin") ) model += ".bin";

				uf::stl::string path = "OBJ://" + model;
				meshPath = path;
				auto it = std::find( graph.meshes.begin(), graph.meshes.end(), path );
				if ( it != graph.meshes.end() ) {
					node.mesh = (int32_t)std::distance(graph.meshes.begin(), it);
				} else if ( !impl::modelBlacklist.count( model ) ) {
					size_t meshID = graph.meshes.size();
					ext::lgs::Skeleton skeleton;
					if ( ext::lgs::loadBin( graph, path, &skeleton ) ) {
						node.mesh = (int32_t)(meshID);
						if ( !skeleton.empty() ) ctx.skeletons[path] = std::move( skeleton );
					} else {
						node.mesh = -1;
					}
				}
			}

			// bind door
			PropertyDoor doorProp;
			bool isDoor = false, isRotating = false;
			if ( ( isDoor = ctx.findInheritedProperty( objectID, ctx.properties.rotDoor, doorProp ) ) ) {
				metadata["door"]["is_rotating"] = isRotating = true;
			} else if ( ( isDoor = ctx.findInheritedProperty( objectID, ctx.properties.transDoor, doorProp ) ) ) {
				metadata["door"]["is_rotating"] = false;
			}

			if ( isDoor ) {
				if ( isRotating ) {
					// (angles in degrees and a speed in radians a second, which are not a world's to scale. The angles are absolute and the door turns the way `clockwise` says until it is at the open one: 270 turned clockwise is 90 degrees away. Dark's axes are right handed and ours are not, so a turn one way there is the other here)
					float sweep = std::fmod( doorProp.open - doorProp.closed, 360.0f );
					if ( sweep < 0.0f ) sweep += 360.0f;
					if ( doorProp.clockwise && sweep > 0.0f ) sweep -= 360.0f;
					metadata["door"]["closed"] = 0.0f;
					metadata["door"]["open"] = -sweep;
					metadata["door"]["speed"] = doorProp.base_speed;
				} else {
					// (a sliding door's closed and open are lengths and its speed a length a second)
					metadata["door"]["closed"] = doorProp.closed * impl::darkToMeters;
					metadata["door"]["open"] = doorProp.open * impl::darkToMeters;
					metadata["door"]["speed"] = doorProp.base_speed * impl::darkToMeters;
				}
				metadata["door"]["axis"] = doorProp.axis;
				metadata["door"]["status"] = doorProp.status;
			}

			// bind class tags
			uf::stl::string classTags;
			if ( ctx.findInheritedProperty( objectID, ctx.properties.classTag, classTags ) ) {
				metadata["class_tags"] = classTags;
			}

			// bind object sound name
			uf::stl::string objSound;
			if ( ctx.findInheritedProperty( objectID, ctx.properties.objSoundName, objSound ) ) {
				metadata["sound"]["schema"] = objSound;
			}

			// bind ambient sound
			PropertyAmbient ambient;
			if ( ctx.findInheritedProperty( objectID, ctx.properties.ambient, ambient ) ) {
				uf::stl::string schemaName(ambient.schemaName, strnlen(ambient.schemaName, 16));

				metadata["sound"]["schema"] = schemaName;
				metadata["sound"]["volume"] = ambient.override_volume;
				metadata["sound"]["radius"] = ambient.radius * impl::darkToMeters;
				metadata["sound"]["flags"]  = ambient.flags;
			}

			// bind script
			uf::stl::vector<uf::stl::string> scripts;
			if ( ctx.findInheritedProperty( objectID, ctx.properties.script, scripts ) ) {
				for ( const auto& s : scripts ) {
					metadata["scripts"].emplace_back(s);
				}
			}

			// bind render states
			int32_t renderType = impl::PropertyRenderTypeEnum::RENDER_NORMALLY;
			ctx.findInheritedProperty( objectID, ctx.properties.renderType, renderType );

			int32_t isInvisible = 0;
			ctx.findInheritedProperty( objectID, ctx.properties.invisible, isInvisible );

			if ( renderType == impl::PropertyRenderTypeEnum::RENDER_NOT_AT_ALL ||
				 renderType == impl::PropertyRenderTypeEnum::RENDER_EDITOR_ONLY ||
				 isInvisible != 0 )
			{
				metadata["render"]["visible"] = false;
			} else {
				metadata["render"]["visible"] = true;
			}

			if ( renderType == impl::PropertyRenderTypeEnum::RENDER_UNLIT ) {
				metadata["render"]["unlit"] = true;
			}

			float renderAlpha = 1.0f;
			if ( ctx.findInheritedProperty( objectID, ctx.properties.renderAlpha, renderAlpha ) ) {
				metadata["render"]["alpha"] = renderAlpha;
			}

			float selfIllum = 0.0f;
			if ( ctx.findInheritedProperty( objectID, ctx.properties.selfIllum, selfIllum ) ) {
				metadata["render"]["emissive"] = selfIllum;
			}

			int32_t objShad = 1;
			if ( ctx.findInheritedProperty( objectID, ctx.properties.objShad, objShad ) ) {
				metadata["render"]["cast_shadows"] = (objShad != 0);
			}

			PropertyJointPos jointPos;
			if ( ctx.findInheritedProperty( objectID, ctx.properties.jointPos, jointPos ) ) {
				for (int j = 0; j < 6; ++j) {
					metadata["render"]["joints"].emplace_back(jointPos.el[j]);
				}
			}

			PropertyBitmapWorldspace bmpWorld;
			if ( ctx.findInheritedProperty( objectID, ctx.properties.bitmapWorldspace, bmpWorld ) ) {
				metadata["render"]["bitmap_worldspace"]["x_size"] = bmpWorld.x_size;
				metadata["render"]["bitmap_worldspace"]["y_size"] = bmpWorld.y_size;
			}

			int32_t bmpAnim = 0;
			if ( ctx.findInheritedProperty( objectID, ctx.properties.bitmapAnimation, bmpAnim ) ) {
				metadata["render"]["bitmap_animation_flags"] = bmpAnim;
			}

			// bind trip f l ags
			int32_t tripFlags = 0;
			if ( ctx.findInheritedProperty( objectID, ctx.properties.tripFlags, tripFlags ) ) {
				metadata["trip_flags"] = tripFlags;
			}

			// bind frobbage
			PropertyFrobInfo frob;
			bool isFrobbable = false;
			if ( ctx.findInheritedProperty(objectID, ctx.properties.frobInfo, frob) ) {
				isFrobbable = frob.world_action != 0;
				
				metadata["frob"]["world"] 	= frob.world_action;
				metadata["frob"]["inv"] 	= frob.inv_action;
				metadata["frob"]["tool"] 	= frob.tool_action;
			}

			// bind physics
			PropertyPhysType physType;
			// to-do: optimize this as it incurs ~1.5ms even with everything being marked as static
			if ( ctx.findInheritedProperty( objectID, ctx.properties.physType, physType ) && physType.type != impl::PropertyPhysType::NONE ) {
				auto& physMeta = node.metadata["physics"];

				if ( physType.type == impl::PropertyPhysType::OBB ) {
					physMeta["type"] = "obb";
				} else if ( physType.type == impl::PropertyPhysType::SPHERE || physType.type == impl::PropertyPhysType::SPHERE_HAT ) {
					physMeta["type"] = "sphere";
					physMeta["radius"] = 0.5f;
				} else {
					physMeta["type"] = "mesh";
				}

				PropertyPhysAttr physAttr;
				if ( ctx.findInheritedProperty( objectID, ctx.properties.physAttr, physAttr ) ) {
					bool isStaticOBB = (physType.type == impl::PropertyPhysType::OBB || physAttr.edge_trigger != 0);
					bool isCompletelyResting = (physAttr.rest_axes & 0x7);

					physMeta["mass"] = (isStaticOBB || isCompletelyResting) ? 0.0f : physAttr.mass;
					physMeta["friction"] = physAttr.base_friction;
					physMeta["restitution"] = physAttr.elasticity;
					physMeta["gravity"] = uf::vector::encode( pod::Vector3f{0.0f, -impl::darkGravity * physAttr.gravity, 0.0f} );

					if ( physAttr.edge_trigger != 0 ) {
						physMeta["category"] = "trigger";
						physMeta["inertia"] = false;
					}

					pod::Vector3f linearFactor = { 1.0f, 1.0f, 1.0f };
					if ( physAttr.rest_axes & 0x1 ) linearFactor.x = 0.0f;
					if ( physAttr.rest_axes & 0x2 ) linearFactor.y = 0.0f;
					if ( physAttr.rest_axes & 0x4 ) linearFactor.z = 0.0f;

					pod::Vector3f angularFactor = { 1.0f, 1.0f, 1.0f };
					if ( !(physAttr.rot_axes & 0x1) ) angularFactor.x = 0.0f;
					if ( !(physAttr.rot_axes & 0x2) ) angularFactor.y = 0.0f;
					if ( !(physAttr.rot_axes & 0x4) ) angularFactor.z = 0.0f;

					// (which axes it is free along: the game's x, y, z are our x, z, y, and they are not lengths)
					physMeta["linearFactor"] = uf::vector::encode( impl::convertPos_NewDark( linearFactor, 1.0f ) );
					physMeta["angularFactor"] = uf::vector::encode( impl::convertPos_NewDark( angularFactor, 1.0f ) );
				}

				PropertyPhysDims physDims;
				if ( ctx.findInheritedProperty( objectID, ctx.properties.physDims, physDims ) ) {
					if ( physType.type == impl::PropertyPhysType::OBB ) {
						pod::Vector3f center = impl::convertPos_NewDark( physDims.offset[0] ) * physicalScale;
						pod::Vector3f extent = impl::convertPos_NewDark( uf::vector::abs( physDims.size ) ) * 0.5f * physicalScale;

						if ( physAttr.edge_trigger != 0 ) extent += impl::darkToMeters; // (a unit of slack: the player is 1.2 wide)
						if ( extent > 0.f ) physMeta["extent"] = uf::vector::encode(extent);
						if ( !(center == 0.f) ) physMeta["center"] = uf::vector::encode(center);
					} else if ( physType.type == impl::PropertyPhysType::SPHERE || physType.type == impl::PropertyPhysType::SPHERE_HAT ) {
						pod::Vector3f offset = impl::convertPos_NewDark(physDims.offset[0]) * physicalScale;
						if ( physDims.radius[0] > 0.f ) physMeta["radius"] = physDims.radius[0] * impl::darkToMeters * physicalScale;
						if ( !(offset == 0.f) ) physMeta["offset"] = uf::vector::encode(offset);
					}
				}

				PropertyPhysState physState;
				if ( ctx.findInheritedProperty( objectID, ctx.properties.physState, physState ) ) {
					pod::Vector3f vel = impl::convertPos_NewDark(physState.velocity); // (units a second)
					pod::Vector3f angVel = -pod::Vector3f{ physState.rot_velocity.x, physState.rot_velocity.z, physState.rot_velocity.y }; // (an angular velocity is an axis: under the swap of two axes, which is a reflection, it comes out negated)

					if ( !(vel == 0.f) ) physMeta["velocity"] = uf::vector::encode(vel);
					if ( !(angVel == 0.f) ) physMeta["angularVelocity"] = uf::vector::encode(angVel);
				}
			} else if ( node.mesh != -1 && (isDoor || isFrobbable) ) {
				auto& physMeta = node.metadata["physics"];
				physMeta["type"] = "obb";
				physMeta["mass"] = 0.0f;
			}

			// fill out metadata
			{
				metadata["id"] = objectID;
				metadata["cell"] = position.cell;	
				metadata["archetype"] = archetype;
			}

			// bind light (at the end because we insert a new node)
			// to-do: verify if this doesn't double up on lights
			PropertyLight light;
			if ( ctx.findInheritedProperty( objectID, ctx.properties.light, light ) ) {
				PropertyLightColor lightColor = { 0.0f, 0.0f }; // (white when it has none)
				ctx.findInheritedProperty( objectID, ctx.properties.lightColor, lightColor );
				const pod::Vector3f hostScale = node.transform.scale; // (before the node is added: it may move)

				// create new node
				auto lightNodeName = FMT_FORMAT("{}_light", node.name);
				auto lightNodeID = graph.nodes.size();
				auto& lightNode = graph.nodes.emplace_back();
				lightNode.name = lightNodeName;
				// (the light is where its host's space says, which is not scaled by the host's model scale)
				lightNode.transform.position = impl::convertPos_NewDark( light.offset ) / hostScale;
				graph.nodes[nodeID].children.emplace_back(lightNodeID);

				// (found at 0.7 m a unit: a world smaller by a ratio needs a light that reaches less far by that ratio and is weaker by its square, which is how it falls off, to look the same)
				const float found = 0.7f, ratio = impl::darkToMeters / found;
				float radiusFactor = 1.2f * ratio;
				float intensityFactor = 0.05f * ratio * ratio;
				graph.lights[FMT_FORMAT("{}_{}", lightNode.name, lightNodeID)] = {
					.range = light.radius * radiusFactor,
					.color = impl::hsbToRgb( lightColor.hue, lightColor.saturation ),
					.intensity = light.brightness * intensityFactor,
				};

				// set emissive factor
			}

			// a creature in a pose: its bones, and the pose on them (after the others, which add nodes: the references above are not good past this point). The pose it is given is a motion, by name or the one the database has for some tags, at a frame of it;
			// a creature with none is where its mission saved it
			if ( hasPose && graph.nodes[nodeID].mesh >= 0 && ctx.skeletons.count( meshPath ) ) {
				uf::stl::unordered_map<int32_t, pod::Vector4f> rotations;
				bool posed = false;
				if ( hasCretPose ) {
					uf::stl::string motion = cretPose.type == 1 ? uf::stl::string( cretPose.motion, strnlen( cretPose.motion, 80 ) ) : uf::stl::string();
					if ( cretPose.type == 0 ) ctx.motions.find( hasSaved ? impl::actorOfCreature( ctx.creatures.at( objectID ).type ) : 0, uf::stl::string( cretPose.motion, strnlen( cretPose.motion, 80 ) ), motion );
					posed = !motion.empty() && impl::readPose( motion, cretPose.frac, rotations );
				}
				// A creature with no pose that has not turned a joint is one that has not started: its mission saved it in the rest pose, and the game's AI has it make its idle motion (what a creature of its kind does for "stand")
				// as soon as it runs. It is in that idle from its first frame, and plays it over and over when the graph's `dark.creatures.idle` is not false
				bool living = false;
				if ( !posed && hasSaved ) {
					float turned = 0.0f;
					for ( const auto& q : ctx.creatures.at( objectID ).rotations ) turned += std::abs( q.x ) + std::abs( q.y ) + std::abs( q.z );
					living = turned < 1.0e-3f;
				}
				uf::stl::string idle;
				impl::MotionClip clip;
				if ( living ) {
					uf::stl::string tags;
					ctx.findInheritedProperty( objectID, ctx.properties.motActorTags, tags );
					tags += tags.empty() ? "stand" : ", stand";
					if ( graph.metadata["dark"]["creatures"]["idle"].as<bool>( true ) && ctx.motions.find( impl::actorOfCreature( ctx.creatures.at( objectID ).type ), tags, idle ) && impl::readClip( idle, clip ) ) {
						for ( const auto& [joint, track] : clip.rotations ) rotations[joint] = track.front();
						posed = true;
					}
				}
				if ( !posed && hasSaved ) {
					const auto& saved = ctx.creatures.at( objectID );
					for ( size_t joint = 0; joint < saved.rotations.size(); ++joint ) rotations[(int32_t) joint] = saved.rotations[joint];
					posed = !rotations.empty();
				}
				if ( posed ) {
					UF_MSG_DEBUG_IN( Asset, "Creature {} ({}): posed from {}, {} rotations, {}", objectID, graph.nodes[nodeID].name, hasCretPose ? "a motion" : "what the mission saved", rotations.size(), meshPath );
					impl::buildCreature( graph, (int32_t) nodeID, ctx.skeletons.at( meshPath ), rotations );
					if ( !idle.empty() && !clip.rotations.empty() ) impl::playCreature( graph, (int32_t) nodeID, ctx.skeletons.at( meshPath ), clip, idle, (float) ( objectID % 97 ) * 0.173f );
					graph.metadata["renderer"]["skinned"] = true; // (the graph draws its skinned meshes and keeps their joints: the others have no joints and are drawn as they were, and together as they were)
					graph.metadata["renderer"]["shared skins"] = true;
				} else {
					UF_MSG_DEBUG_IN( Asset, "Creature {} ({}): no pose", objectID, graph.nodes[nodeID].name );
				}
			} else if ( hasPose ) {
				UF_MSG_DEBUG_IN( Asset, "Creature {} ({}): {} {}", objectID, graph.nodes[nodeID].name, graph.nodes[nodeID].mesh < 0 ? "no mesh" : "no skeleton for", meshPath );
			}
		}
	}

	void processLinks( pod::Graph& graph, const impl::DarkContext& ctx ) {
		uf::stl::unordered_map<int32_t, size_t> objectToNode;
		for ( size_t i = 0; i < graph.nodes.size(); ++i ) {
			auto& node = graph.nodes[i];
			if ( node.metadata["dark"].isObject() && node.metadata["dark"]["id"].is<int>() ) {
				int32_t objId = node.metadata["dark"]["id"].as<int32_t>();
				objectToNode[objId] = i;
			}
		}

		bool hasStart = false;
		for ( const auto& link : ctx.links ) {
			if ( !objectToNode.count(link.sourceId) ) continue;

			uf::stl::string flavor = "";
			if ( ctx.linkFlavorNames.count(link.flavor) ) {
				flavor = ctx.linkFlavorNames.at(link.flavor);
			} else {
				flavor = FMT_FORMAT("Unknown_{}", link.flavor);
			}

			size_t sourceIdx = objectToNode[link.sourceId];
			auto& srcNode = graph.nodes[sourceIdx];

			// (the player is made where the marker that has a `PlayerFactory` link is, the mission's "Starting Point" (the link is to the archetype of the player, which is not an object of the mission). The game takes
			// the link whose data is the player's number, 0, or else one with none; that data is not read, so the first. A graph spawns its player at the node the engine knows as a map's `info_player_start`)
			if ( flavor == "PlayerFactory" && !hasStart ) {
				hasStart = true;
				srcNode.metadata["dark"]["startingPoint"] = srcNode.name;
				srcNode.name = "info_player_start";
			}

			if ( !objectToNode.count(link.destId) ) continue;

			size_t destIdx  = objectToNode[link.destId];
			auto& connection = srcNode.metadata["dark"]["connections"].emplace_back();

			connection["flavor"] = flavor;
			connection["target_node"] = graph.nodes[destIdx].name;
			connection["target_id"] = link.destId;

			auto& inConnection = graph.nodes[destIdx].metadata["dark"]["incoming_connections"].emplace_back();
			inConnection["flavor"] = flavor;
			inConnection["source_id"] = link.sourceId;

			// (a path of a moving terrain says how fast it goes along it, in metres a second, and how long it waits at the end of it, in seconds)
			if ( auto path = ctx.terrainPaths.find( link.id ); path != ctx.terrainPaths.end() ) {
				connection["speed"] = inConnection["speed"] = path->second.speed * impl::darkToMeters;
				connection["pause"] = inConnection["pause"] = path->second.pause * 0.001f;
			}
		}
	}
}

#endif
