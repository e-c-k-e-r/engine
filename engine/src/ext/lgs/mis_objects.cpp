#if UF_USE_LGS
#include "mis_internal.h"

namespace impl {
	// do not load these
	uf::stl::unordered_set<uf::stl::string> modelBlacklist = {
		"playbox.bin",
		"fx_particle.bin",
		"spark_.bin"
	};
	void loadObjects( pod::Graph& graph, const impl::DarkContext& ctx ) {
		for ( auto objectID = 0; objectID < ctx.objects.size(); ++objectID ) {
			if ( !ctx.objects[objectID] ) continue; // inactive object
			if ( ctx.properties.position.count(objectID) == 0 ) continue; // no position bound

			auto nodeID = graph.nodes.size();			
			auto& node = graph.nodes.emplace_back();
			auto& metadata = node.metadata["dark"];

			// bind name
			uf::stl::string archetype = "Unknown";
			ctx.findInheritedProperty(objectID, ctx.archetypes, archetype);

			if ( ctx.customNames.count(objectID) ) {
				node.name = uf::stl::string(ctx.customNames.at(objectID).c_str());
			} else {
				if ( archetype != "Unknown" ) node.name = uf::stl::string(archetype.c_str());
				if ( node.name.empty()) node.name = FMT_FORMAT("object #{}", objectID);
			}
			
			// bind position
			PropertyPosition position = ctx.properties.position.at(objectID); {
				// intentionally out of order so the struct can stay in the same order
				// auto facing = pod::Vector3f{ position.heading, position.bank, position.pitch } * -M_PI / 32768.0f;
				auto facing = pod::Vector3f{ position.facing[0], position.facing[2], position.facing[1] } * -M_PI / 32768.0f;

				auto qPitch   = uf::quaternion::axisAngle(pod::Vector3f{1.0f, 0.0f, 0.0f}, facing.x);
				auto qHeading = uf::quaternion::axisAngle(pod::Vector3f{0.0f, 1.0f, 0.0f}, facing.y);
				auto qBank	  = uf::quaternion::axisAngle(pod::Vector3f{0.0f, 0.0f, 1.0f}, facing.z);

				node.transform.position = impl::convertPos_NewDark( position.position );
				node.transform.orientation = uf::quaternion::multiply(qHeading, uf::quaternion::multiply(qBank, qPitch));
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
			uf::stl::string modelName;
			if ( ctx.findInheritedProperty( objectID, ctx.modelNames, modelName ) && !modelName.empty() ) {
				uf::stl::string model = uf::stl::string(modelName.c_str());
				std::transform( model.begin(), model.end(), model.begin(), ::tolower );

				if ( !model.ends_with(".bin") ) model += ".bin";

				uf::stl::string path = "OBJ://" + model;
				auto it = std::find( graph.meshes.begin(), graph.meshes.end(), path );
				if ( it != graph.meshes.end() ) {
					node.mesh = (int32_t)std::distance(graph.meshes.begin(), it);
				} else if ( !impl::modelBlacklist.count( model ) ) {
					size_t meshID = graph.meshes.size();
					if ( ext::lgs::loadBin( graph, path ) ) {
						node.mesh = (int32_t)(meshID);
					} else {
						node.mesh = -1;
					}
				}
			}

			// bind door
			PropertyDoor doorProp;
			bool isDoor = false;
			if ( ( isDoor = ctx.findInheritedProperty( objectID, ctx.properties.rotDoor, doorProp ) ) ) {
				metadata["door"]["is_rotating"] = true;
			} else if ( ( isDoor = ctx.findInheritedProperty( objectID, ctx.properties.transDoor, doorProp ) ) ) {
				metadata["door"]["is_rotating"] = false;
			}

			if ( isDoor ) {
				metadata["door"]["closed"] = doorProp.closed;
				metadata["door"]["open"] = doorProp.open;
				metadata["door"]["speed"] = doorProp.base_speed * impl::darkToMeters;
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
					physMeta["gravity"] = uf::vector::encode( pod::Vector3f{0.0f, -0.0981f * physAttr.gravity, 0.0f} );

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

					pod::Vector3f linFactor = uf::vector::abs( impl::convertPos_NewDark( linearFactor ) );
					pod::Vector3f angFactor = uf::vector::abs( impl::convertPos_NewDark( angularFactor ) );

					physMeta["linearFactor"] = uf::vector::encode(linearFactor);
					physMeta["angularFactor"] = uf::vector::encode(angularFactor);
				}

				PropertyPhysDims physDims;
				if ( ctx.findInheritedProperty( objectID, ctx.properties.physDims, physDims ) ) {
					if ( physType.type == impl::PropertyPhysType::OBB ) {
						pod::Vector3f center = impl::convertPos_NewDark( physDims.offset[0] );
						pod::Vector3f extent = impl::convertPos_NewDark( uf::vector::abs( physDims.size ) ) * 0.5f;

						if ( physAttr.edge_trigger != 0 ) extent += 1.0f;
						if ( extent > 0.f ) physMeta["extent"] = uf::vector::encode(extent);
						if ( !(center == 0.f) ) physMeta["center"] = uf::vector::encode(center);
					} else if ( physType.type == impl::PropertyPhysType::SPHERE || physType.type == impl::PropertyPhysType::SPHERE_HAT ) {
						pod::Vector3f offset = impl::convertPos_NewDark(physDims.offset[0]);
						if ( physDims.radius[0] > 0.f ) physMeta["radius"] = physDims.radius[0] * impl::darkToMeters;
						if ( !(offset == 0.f) ) physMeta["offset"] = uf::vector::encode(offset);
					}
				}

				PropertyPhysState physState;
				if ( ctx.findInheritedProperty( objectID, ctx.properties.physState, physState ) ) {
					pod::Vector3f vel = impl::convertPos_NewDark(physState.velocity, 1.0f);
					pod::Vector3f angVel = { physState.rot_velocity.x, physState.rot_velocity.z, physState.rot_velocity.y };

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
				// create new node
				auto lightNodeName = FMT_FORMAT("{}_light", node.name);
				auto lightNodeID = graph.nodes.size();
				auto& lightNode = graph.nodes.emplace_back();
				lightNode.name = lightNodeName;
				graph.nodes[nodeID].children.emplace_back(lightNodeID);

				float radiusFactor = 1.2f;
				float intensityFactor = 0.05f;
				graph.lights[FMT_FORMAT("{}_{}", lightNode.name, lightNodeID)] = {
					.range = light.radius * radiusFactor,
					.color = impl::hsvToRgb(light.hue, light.saturation, 1.0f),
					.intensity = light.brightness * intensityFactor,
				};

				// set emissive factor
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

			if ( !objectToNode.count(link.destId) ) continue;

			size_t destIdx  = objectToNode[link.destId];
			auto& connection = srcNode.metadata["dark"]["connections"].emplace_back();

			connection["flavor"] = flavor;
			connection["target_node"] = graph.nodes[destIdx].name;
			connection["target_id"] = link.destId;

			auto& inConnection = graph.nodes[destIdx].metadata["dark"]["incoming_connections"].emplace_back();
			inConnection["flavor"] = flavor;
			inConnection["source_id"] = link.sourceId;
		}
	}
}

#endif
