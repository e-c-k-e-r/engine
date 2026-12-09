#include <uf/engine/graph/graph.h>
#include <uf/engine/gi/static.h>
#include <uf/ext/gltf/gltf.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/math/physics/material.h>
#include <uf/utils/math/hash.h>
#include <uf/utils/debug/profile.h>
#include <uf/utils/mesh/grid.h>
#include <uf/utils/thread/thread.h>
#include <uf/utils/string/base64.h>
#include <uf/utils/graphic/graphic.h>
#include <uf/utils/camera/camera.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/memory/map.h>
#include <uf/utils/memory/unordered_set.h>
#include <uf/utils/memory/memcpy.h>
#include <uf/ext/xatlas/xatlas.h>
#include <uf/ext/ffx/fsr.h>
#include <uf/utils/math/physics/broadphase/bvh.h>

#include <uf/engine/ext.h>

#if UF_ENV_DREAMCAST
	#define UF_DEBUG_TIMER_MULTITRACE_START(...) UF_TIMER_MULTITRACE_START(__VA_ARGS__)
	#define UF_DEBUG_TIMER_MULTITRACE(...) UF_TIMER_MULTITRACE(__VA_ARGS__)
	#define UF_DEBUG_TIMER_MULTITRACE_END(...) UF_TIMER_MULTITRACE_END(__VA_ARGS__)
#else
	#define UF_DEBUG_TIMER_MULTITRACE_START(...)
	#define UF_DEBUG_TIMER_MULTITRACE(...)
	#define UF_DEBUG_TIMER_MULTITRACE_END(...)
#endif


// to-do: fix LOD1+ breaking

#include <uf/engine/graph/residency.h>

#include "graph_internal.h"

using namespace graphdetail;

namespace {
	// image halved `times`, no fewer than 8 texels on the shorter side
	int detailFor( const pod::Image& image, int wanted ) {
		int level = std::max( wanted, 0 );
		while ( level > 0 && ( std::min( image.size.x, image.size.y ) >> level ) < 8 ) --level;
		return level;
	}
	uf::Image halvedTimes( const uf::Image& image, int times ) {
		uf::Image out;
		static_cast<pod::Image&>( out ) = image;
		for ( int i = 0; i < times; ++i ) static_cast<pod::Image&>( out ) = uf::image::halve( out );
		return out;
	}
}

void uf::graph::reload( pod::Graph& graph, pod::Node& node ) {
	if ( !node.entity || node.object == uf::graph::OBJECT_GIVEN_BACK ) return;
	auto& scene = uf::scene::getCurrentScene();
	auto& storage = uf::graph::getStorage( graph );
	auto& graphMetadataJson = graph.metadata;

	auto& entity = node.entity->as<uf::Object>();
	auto& metadataJson = entity.getComponent<uf::Serializer>();
	auto& primitives = storage.primitives.map[graph.primitives[node.mesh]];
	auto& tag = node.metadata["tag"];

	auto meshName = graph.meshes[node.mesh];
	// decision at queue time may be stale, a mesh given up in between has no data
	if ( graphdetail::layoutOf( storage ).meshes.count( meshName ) > 0 ) return;
	auto& mesh = storage.meshes.map[meshName];

	bool graphicOwner = graphMetadataJson["renderer"]["render"].as<bool>();
	bool isSkinned = graphMetadataJson["renderer"]["skinned"].as<bool>() && !graphMetadataJson["renderer"]["shared skins"].as<bool>();
	if ( graphicOwner ) {
		if ( isSkinned ) {
			graphicOwner = true;
		} else {
			auto objectKeyName = keyedID(storage.instances.map[graph.primitives[node.mesh]].front().objectID);
			graphicOwner = storage.entities[objectKeyName] == &entity;
		}
	}

	if ( graphicOwner ) {
		bool exists = entity.hasComponent<uf::renderer::Graphic>();
		if ( exists ) {
			auto& graphic = entity.getComponent<uf::renderer::Graphic>();
			bool rebuild = graphic.updateMesh( mesh );
			if ( bindTextures( graph, graphic ) ) {
				rebuild = true;
			}
			if ( rebuild ) {
			#if !UF_USE_OPENGL
				bindBuffers( graph, graphic, mesh );
				bindAddresses( graph, graphic, mesh, primitives );
			#endif
				uf::renderer::states::rebuild = true;
				rewriteSets( graph, node );
			}
		} else {
			uf::graph::initializeGraphics( graph, entity, mesh, primitives );
		}
		uf::graph::touch( storage, graph.primitives[node.mesh] );
	}

	// bind mesh to physics state
	{
		auto& phyziks = tag["physics"];
		if ( !ext::json::isObject( phyziks ) ) phyziks = metadataJson["physics"];
		else metadataJson["physics"] = phyziks;

		if ( ext::json::isObject( phyziks ) ) {
			uf::stl::string type = phyziks["type"].as<uf::stl::string>();
			bool isMesh = type == "mesh" || type == "hull";
			// cringe
			if ( isMesh ) {	
				auto& bvh = storage.bvhs[meshName];
				float mass = phyziks["mass"].as(0.0f);
				auto created = entity.hasComponent<pod::PhysicsBody>();
				auto& body = entity.getComponent<pod::PhysicsBody>();
				if ( !created ) {
					auto center = uf::vector::decode( phyziks["center"], pod::Vector3f{} );
					uf::physics::create( entity, mass, center );
				}
				bool initialized = false;
				// to-do: find a better initialization marker
				switch ( body.collider.type ) {
					case pod::ShapeType::MESH:
					case pod::ShapeType::CONVEX_HULL:
						initialized = true;
					break;
				}
				if ( !initialized ) {
					uf::physics::initialize( body, mesh, bvh, type != "mesh" );

					uf::physics::configureMaterial( body, phyziks );
					body.inverseInertiaTensor = uf::vector::decode( phyziks["inertia"], body.inverseInertiaTensor );
					body.gravity = uf::vector::decode( phyziks["gravity"], body.gravity );
				} else {
					uf::physics::update( body );
				}
			}
		}
	}
}
void uf::graph::reload( pod::Graph& graph ) {
	auto& scene = uf::scene::getCurrentScene();
	auto& storage = uf::graph::getStorage( graph );
	auto& graphMetadataJson = graph.metadata;

	uf::stl::unordered_map<uf::stl::string, TextureDescriptor> textureDescriptors;
	uf::stl::unordered_map<uf::stl::string, uf::stl::vector<int32_t>> textureDeps;

	// what a reload asked to be read (mesh draws, buffers, textures) is outstanding until it arrives, nothing is asked again meanwhile
	// a count, since both kinds of work are in it; a texture only reload used to set a flag that a mesh's came back to clear
	static size_t outstanding = 0;
	static double outstandingSince = 0.0;
	if ( outstanding > 0 ) {
		if ( uf::physics::time::current - outstandingSince < 15.0 ) return;
		UF_MSG_WARNING( "Graph: what a reload asked to be read has not arrived in 15 s: it is asked for again" );
		outstanding = 0;
	}
	auto begin = [&]() { if ( outstanding++ == 0 ) outstandingSince = uf::physics::time::current; };
	auto arrived = []() { if ( outstanding > 0 ) --outstanding; };

	struct PendingMeshWork {
		bool needsFullLoad = false;
		bool needsSparseUpdate = false;
		bool needsFallbackBinding = false;
		bool needsBvhLoad = false;
		uf::stl::vector<int8_t> queuedLODs;
		uf::stl::vector<int32_t> dependentNodes;
	};

	struct ActiveDraw {
		size_t drawID;
		int8_t lodLevel;
		uint32_t fileVertexID;
		bool canReuse;
		pod::DrawCommand oldCmd;
	};

	struct LoadMeshContext {
		int32_t meshID;
		uf::stl::vector<int32_t> deps;
		uf::stl::atomic<int> pendingReads{0};
		uf::stl::vector<uint8_t> bvhRawBuffer;
		uf::stl::unordered_map<size_t, uf::stl::vector<uint8_t>> completedBuffers;

		uint32_t vertexCount = 0;
		uint32_t indexCount = 0;
		uf::stl::vector<std::pair<size_t, pod::DrawCommand>> updatedCommands;
		uf::stl::unordered_map<size_t, size_t> bufferSizes;
	};

	uf::stl::unordered_map<int32_t, PendingMeshWork> pendingMeshes;
	uf::asset::Read::container_t readQueue;

	auto oldHash = graph.settings.stream.hash;
	auto newHash = oldHash;

	const auto slots = uf::graph::textureSlots( storage );
	int drawLevel = 0;
	auto registerTexture = [&](int32_t texturePlace, bool isSRGB, bool visible, int32_t nodeIndex, bool cube = false) {
		const auto imageKey = uf::graph::imageOf( storage, slots, texturePlace, cube );
		if ( imageKey.empty() ) return;
		auto found = storage.images.map.find( imageKey );
		if ( found == storage.images.map.end() ) return;
		auto& desc = textureDescriptors[imageKey];
		desc.srgb = isSRGB;
		desc.references += visible ? 1 : 0;
		if ( visible ) desc.level = (uint8_t) std::min<int>( desc.level, drawLevel );
		desc.layers = found->second.handle.layers;
		desc.cube = desc.cube || cube;
		textureDeps[imageKey].emplace_back(nodeIndex);
	};
	auto registerDraw = [&](const pod::Primitive& primitive, bool visible, int32_t nodeIndex) {
		registerTexture(primitive.instance.lightmapID, false, visible, nodeIndex);
		registerTexture(primitive.instance.cubemapID, false, visible, nodeIndex, true);
		const auto place = primitive.instance.materialID;
		if ( place < 0 || place >= (int32_t) storage.materials.keys.size() ) return;
		auto material = storage.materials.map.find( storage.materials.keys[place] );
		if ( material == storage.materials.map.end() ) return;
		registerTexture(material->second.indexAlbedo, true, visible, nodeIndex);
		registerTexture(material->second.indexNormal, false, visible, nodeIndex);
		registerTexture(material->second.indexEmissive, false, visible, nodeIndex);
		registerTexture(material->second.indexOcclusion, false, visible, nodeIndex);
		registerTexture(material->second.indexMetallicRoughness, false, visible, nodeIndex);
		registerTexture(material->second.indexTransmission, false, visible, nodeIndex);
		registerTexture(material->second.indexCubemap, true, visible, nodeIndex, true);
	};

	for ( auto& node : graph.nodes ) {
		if ( !(0 <= node.mesh && node.mesh < graph.meshes.size()) ) continue;
		if ( !node.entity ) continue;

		auto& entity = node.entity->as<uf::Object>();

		auto meshName = graph.meshes[node.mesh];
		auto& mesh = storage.meshes.map[meshName];
		auto& meshStream = graph.streams.meshes[meshName];
		auto& primitives = storage.primitives.map[graph.primitives[node.mesh]];

		const bool streamed = node.index == graph.settings.stream.world && !meshStream.buffers.empty() && !primitives.empty() && graph.settings.stream.draws.size() == primitives.size();

		bool needsGraphicBinding = !entity.hasComponent<uf::renderer::Graphic>();
		auto& work = pendingMeshes[node.mesh];
		work.dependentNodes.emplace_back(node.index);
		if ( work.queuedLODs.empty() && primitives.size() > 0 ) {
			work.queuedLODs.resize( primitives.size(), -1 );
		}

		auto& bvh = storage.bvhs.map[meshName];
		auto& bvhStream = graph.streams.bvhs[meshName];
		if ( bvh.indices.empty() && bvhStream.buffer.length > 0 ) {
			work.needsBvhLoad = true;
		}

		if ( streamed && mesh.indirect.count && mesh.indirect.count <= primitives.size() ) {
			work.queuedLODs = graph.settings.stream.draws;

			auto drawCommandHash = uf::algo::fnv1a(work.queuedLODs);
			graph.settings.stream.lastUpdate = uf::physics::time::current;

			if ( drawCommandHash != oldHash ) {
				work.needsSparseUpdate = true;
				newHash = drawCommandHash;
			} else if ( needsGraphicBinding ) {
				work.needsFallbackBinding = true;
			}

		} else {
			bool buffersEmpty = false;
			for ( auto& attribute : mesh.index.attributes ) {
				if ( mesh.buffers[attribute.buffer].empty() && !meshStream.buffers.empty() ) buffersEmpty = true;
			}
			for ( auto& attribute : mesh.vertex.attributes ) {
				if ( mesh.buffers[attribute.buffer].empty() && !meshStream.buffers.empty() ) buffersEmpty = true;
			}

			// a given up mesh has no graphic until asked for (see uf/engine/graph/residency.h)
			auto& meshes = graphdetail::layoutOf( storage ).meshes;
			auto given = meshes.find( meshName );
			if ( !buffersEmpty && given != meshes.end() ) { meshes.erase( given ); given = meshes.end(); }
			if ( buffersEmpty && given != meshes.end() && given->second == uf::graph::MESH_EVICTED ) {}
			else if ( buffersEmpty ) work.needsFullLoad = true;
			else if ( needsGraphicBinding ) work.needsFallbackBinding = true;
		}

		if ( graph.settings.stream.textures ) {
			for ( size_t drawID = 0; drawID < primitives.size(); ++drawID ) {
				auto& primitive = primitives[drawID];
				bool visible = primitive.drawCommand.instances > 0 && primitive.drawCommand.indices > 0;

				drawLevel = streamed && graph.settings.stream.detail && drawID < graph.settings.stream.draws.size() ? std::max<int>( graph.settings.stream.draws[drawID], 0 ) : 0;
				registerDraw( primitive, visible, node.index );
			}
		}
	}

	if ( graph.settings.stream.textures ) for ( auto& node : graph.nodes ) {
		if ( node.entity || node.mesh < 0 || node.mesh >= (int32_t) graph.primitives.size() ) continue;
		auto found = storage.primitives.map.find( graph.primitives[node.mesh] );
		if ( found == storage.primitives.map.end() ) continue;
		for ( auto& primitive : found->second ) registerDraw( primitive, false, node.index );
	}

	graph.settings.stream.hash = newHash;
	uf::graph::touch( graph );

	struct LoadTextureContext {
		uf::stl::string key;
		uf::stl::string formatHint;
		uf::stl::vector<int32_t> deps;
		pod::Image image;
		int detail = 0;
	};

	auto setUpTexture = [&]( uf::renderer::Texture2D& texture, const uf::stl::string& key, const graphdetail::TextureDescriptor& descriptor ) {
			auto filter = uf::renderer::enums::Filter::LINEAR;
			auto& tag = graphMetadataJson["tags"][key];
			if ( !ext::json::isObject( tag ) ) {
				tag["renderer"] = graphMetadataJson["renderer"];
			}

			if ( tag["renderer"]["filter"].is<uf::stl::string>() ) {
				auto mode = uf::string::lowercase( tag["renderer"]["filter"].as<uf::stl::string>("linear") );
				if ( mode == "nearest" ) {
					filter = uf::renderer::enums::Filter::NEAREST;
				}
			}

			texture.layers = descriptor.layers;
			texture.srgb = descriptor.srgb;
			texture.sampler.descriptor.filter.min = filter;
			texture.sampler.descriptor.filter.mag = filter;
	};

	uf::stl::vector<int32_t> evictedUsers;
	const int32_t loadBudget = graph.settings.stream.texturesPerReload;
	int32_t startedLoads = 0, detailsMade = 0;
	for ( auto& [ key, descriptor ] : textureDescriptors ) {
		auto& image = storage.images[key].data;
		auto& texture = storage.images[key].handle;
		bool visible = descriptor.references > 0;
		auto ctx = std::make_shared<LoadTextureContext>();
		int target = 0;
	#if !UF_ENV_DREAMCAST
		if ( graph.settings.stream.detail && !descriptor.cube && descriptor.layers <= 1 && descriptor.level != 255 ) target = std::min<int>( descriptor.level, 2 );
	#endif

		if ( visible && (!texture.generated() || texture.aliased) ) {
			if ( !image.getPixels().empty() ) continue;
			if ( loadBudget > 0 && startedLoads++ >= loadBudget ) continue; // the next reload asks for the rest

			auto& imgStream = graph.streams.images[key];
			size_t readLen = imgStream.buffer.length > 0 ? imgStream.buffer.length : uf::io::size(imgStream.buffer.filename);
			if ( readLen <= 0 ) continue;

			setUpTexture( texture, key, descriptor );

			ctx->key = key;
			ctx->detail = target;
			ctx->formatHint = uf::io::extension(image.getFilename());
			ctx->deps = std::move( textureDeps[key] );
			if ( imgStream.buffer.filename.find(".dtex") != uf::stl::string::npos ) ctx->formatHint = "dtex";

			begin();
			uf::asset::read( readQueue, imgStream.buffer.filename, imgStream.buffer.offset, readLen, [ctx, &graph, arrived](uf::stl::vector<uint8_t>&& buffer) mutable {
				auto& storage = uf::graph::getStorage( graph );
				auto key = ctx->key;

				uf::image::open( ctx->image, buffer, ctx->formatHint, false );
			#if UF_USE_OPENGL && !UF_ENV_DREAMCAST
				if ( key.starts_with("lightmap") ) convertLightmap( ctx->image );
			#endif

				uf::thread::queue( uf::thread::mainThreadName, [ctx, &graph, arrived]() mutable {
					arrived();
					auto& storage = uf::graph::getStorage( graph );
					auto key = ctx->key;
					auto& texture = storage.images[key].handle;
					storage.images[key].data = std::move(ctx->image);

					auto& entry = storage.images[key];
					const int level = detailFor( entry.data, ctx->detail );
					if ( level > 0 ) texture.loadFromImage( halvedTimes( entry.data, level ) ); else texture.loadFromImage( entry.data );
					entry.detail = (uint8_t) level;

					for ( int32_t nodeID : ctx->deps ) {
						auto& node = graph.nodes[nodeID];
						if ( node.entity && node.entity->hasComponent<uf::renderer::Graphic>() ) {
							if ( bindTextures( graph, node.entity->getComponent<uf::renderer::Graphic>() ) ) {
								uf::renderer::states::rebuild = true;
								storage.stale = true;
								rewriteSets( graph, node );
							}
						}
					}

				#if UF_ENV_DREAMCAST
					storage.images[key].data.clear();
				#endif
				});
			});
		} else if ( visible && texture.generated() && !texture.aliased && target != storage.images[key].detail && !image.getPixels().empty() && detailsMade < graph.settings.stream.detailPerReload ) {
			const int level = detailFor( image, target );
			if ( level == storage.images[key].detail ) continue;
			++detailsMade;
			texture.destroy( true );
			texture.aliasTexture( uf::renderer::Texture2D::empty );
			setUpTexture( texture, key, descriptor );
			if ( level > 0 ) texture.loadFromImage( halvedTimes( image, level ) ); else texture.loadFromImage( image );
			storage.images[key].detail = (uint8_t) level;
			for ( int32_t nodeID : textureDeps[key] ) {
				auto& node = graph.nodes[nodeID];
				if ( node.entity && node.entity->hasComponent<uf::renderer::Graphic>() && bindTextures( graph, node.entity->getComponent<uf::renderer::Graphic>() ) ) {
					uf::renderer::states::rebuild = true;
					storage.stale = true;
					rewriteSets( graph, node );
				}
			}
		} else if ( !visible && (texture.generated() && !texture.aliased) && !descriptor.cube && descriptor.layers <= 1 ) {
			// plain 2D only, aliasing a cube map or array to the empty 2D texture shifts every slot after it
			image.clear();
			texture.destroy( true );
			texture.aliasTexture( uf::renderer::Texture2D::empty );
			for ( int32_t nodeID : textureDeps[key] ) evictedUsers.emplace_back( nodeID );
		}
	}
	if ( !evictedUsers.empty() ) {
		std::sort( evictedUsers.begin(), evictedUsers.end() );
		evictedUsers.erase( std::unique( evictedUsers.begin(), evictedUsers.end() ), evictedUsers.end() );
		bool changed = false;
		for ( int32_t nodeID : evictedUsers ) {
			auto& node = graph.nodes[nodeID];
			if ( node.entity && node.entity->hasComponent<uf::renderer::Graphic>() && bindTextures( graph, node.entity->getComponent<uf::renderer::Graphic>() ) ) {
				changed = true;
				rewriteSets( graph, node );
			}
		}
		if ( changed ) {
			uf::renderer::states::rebuild = true;
			storage.stale = true;
		}
	}

	for ( auto& [ meshID, work ] : pendingMeshes ) {
		auto& key = graph.meshes[meshID];
		auto& mesh = storage.meshes.map[key];
		auto& meshStream = graph.streams.meshes[key];
		auto& bvhStream = graph.streams.bvhs[key];
		auto& primitives = storage.primitives.map[graph.primitives[meshID]];

		auto ctx = std::make_shared<LoadMeshContext>();

		// lambda hell, would be nice to instead allow for a void* userdata argument, but for now this isn't every frame so the penalty is negligible
		auto finalizeStream = [ctx, &graph, arrived]() {
			auto& storage = uf::graph::getStorage(graph);
			auto& meshKey = graph.meshes[ctx->meshID];
			auto& mesh = storage.meshes.map[meshKey];
			auto& primitives = storage.primitives.map[graph.primitives[ctx->meshID]];
			auto& bvh = storage.bvhs.map[meshKey];
			auto& bvhStream = graph.streams.bvhs[meshKey];

			for ( auto& [b, buf] : ctx->completedBuffers ) {
				std::swap(mesh.buffers[b], buf);
			}

			mesh.vertex.count = ctx->vertexCount;
			mesh.index.count = ctx->indexCount;

			bool rebuildBvh = false;
			if ( !ctx->bvhRawBuffer.empty() ) {
				if ( !uf::bvh::deserialize( bvh, ctx->bvhRawBuffer ) ) {
					bvhStream.buffer.length = 0;
				}
				ctx->bvhRawBuffer.clear();
				ctx->bvhRawBuffer.shrink_to_fit();
			}
			if ( bvhStream.buffer.length == 0 ) {
				rebuildBvh = true;
			}
			bool bvhValid = !bvh.indices.empty();

			auto& indirectAttr = mesh.indirect.attributes.front();
			pod::DrawCommand* drawCommands = (pod::DrawCommand*) mesh.buffers[indirectAttr.buffer].data();

			size_t cmdsUpdated = 0;
			for ( auto& [drawID, cmd] : ctx->updatedCommands ) {
				primitives[drawID].drawCommand = cmd;
				drawCommands[drawID] = cmd;
			}
			if ( bvhValid && !rebuildBvh ) uf::bvh::flagAsActive( bvh, ctx->updatedCommands );

			mesh.updateDescriptor();
		#if UF_USE_VULKAN && !UF_ENV_DREAMCAST
			uf::gi::meshChanged( graph, ctx->meshID );
		#endif
			if ( rebuildBvh ) {
				uf::bvh::build( bvh, mesh );
			}

			for ( auto nodeID : ctx->deps ) {
				uf::graph::reload( graph, graph.nodes[nodeID] );
			}

		#if UF_USE_OPENGL
			// to-do: only rebuild rendermodes that are bound to this graphic?
			uf::renderer::states::rebuild = true;
			storage.stale = true;
		#endif
			arrived();
		};

		auto finalizeFullLoad = [ctx, &graph, arrived]() {
			auto& storage = uf::graph::getStorage(graph);
			auto& meshKey = graph.meshes[ctx->meshID];
			auto& mesh = storage.meshes.map[meshKey];
			auto& bvh = storage.bvhs.map[meshKey];

			for ( auto& [b, buf] : ctx->completedBuffers ) {
				std::swap(mesh.buffers[b], buf);
			}
			mesh.updateDescriptor();

			if ( !ctx->bvhRawBuffer.empty() ) {
				uf::bvh::deserialize( bvh, ctx->bvhRawBuffer );
				ctx->bvhRawBuffer.clear();
				ctx->bvhRawBuffer.shrink_to_fit();
			}

		#if UF_USE_VULKAN && !UF_ENV_DREAMCAST
			uf::gi::meshChanged( graph, ctx->meshID );
		#endif

			graphdetail::meshArrived( graph, ctx->meshID );
			for ( auto nodeID : ctx->deps ) {
				uf::graph::reload( graph, graph.nodes[nodeID] );
			}
			arrived();
		};

		auto callbackStream = [ctx, finalizeStream]() mutable {
			if ( ctx->pendingReads.fetch_sub(1) != 1 ) return;
			uf::thread::queue( uf::thread::mainThreadName, finalizeStream );
		};

		auto callbackLoad = [ctx, finalizeFullLoad]() mutable {
			if ( ctx->pendingReads.fetch_sub(1) != 1 ) return;
			uf::thread::queue( uf::thread::mainThreadName, finalizeFullLoad );
		};

		if ( work.needsSparseUpdate ) {
			begin();
			uf::stl::vector<ActiveDraw> activeDraws;
			activeDraws.reserve(work.queuedLODs.size());

			ctx->meshID = meshID;
			ctx->deps = std::move(work.dependentNodes);

			auto& attribute = mesh.indirect.attributes.front();
			pod::DrawCommand* drawCommands = (pod::DrawCommand*) mesh.buffers[attribute.buffer].data();

			uf::stl::unordered_map<size_t, size_t> uniqueVertexBuffers;
			for ( auto& attr : mesh.vertex.attributes ) {
				uniqueVertexBuffers[attr.buffer] = attr.stride > 0 ? attr.stride : attr.descriptor.size;
			}

			uf::stl::unordered_map<size_t, size_t> uniqueIndexBuffers;
			for ( auto& attr : mesh.index.attributes ) {
				uniqueIndexBuffers[attr.buffer] = attr.stride > 0 ? attr.stride : attr.descriptor.size;
			}

			for ( size_t drawID = 0; drawID < work.queuedLODs.size(); ++drawID ) {
				auto lodLevel = work.queuedLODs[drawID];
				if ( lodLevel >= 0 ) {
					auto& lod = primitives[drawID].lod.levels[lodLevel];
					bool canReuse = false;
					pod::DrawCommand oldCmd = {};

					if ( drawID < mesh.indirect.count ) {
						oldCmd = drawCommands[drawID];
						if ( oldCmd.vertices == lod.vertices && oldCmd.indices == lod.indices && oldCmd.vertices > 0 ) {
							bool buffersValid = true;

							for ( auto& [bufID, stride] : uniqueVertexBuffers ) {
								size_t oldOffset = oldCmd.vertexID * stride;
								size_t byteCount = lod.vertices * stride;
								if ( bufID >= mesh.buffers.size() || mesh.buffers[bufID].size() < oldOffset + byteCount ) {
									buffersValid = false;
									break;
								}
							}

							if ( buffersValid ) {
								for ( auto& [bufID, stride] : uniqueIndexBuffers ) {
									size_t oldOffset = oldCmd.indexID * stride;
									size_t byteCount = lod.indices * stride;
									if ( bufID >= mesh.buffers.size() || mesh.buffers[bufID].size() < oldOffset + byteCount ) {
										buffersValid = false;
										break;
									}
								}
							}

							canReuse = buffersValid;
						}
					}
					activeDraws.emplace_back(ActiveDraw{drawID, lodLevel, primitives[drawID].lod.levels[lodLevel].vertexID, canReuse, oldCmd});
				} else {
					pod::DrawCommand cmd = {};
					if ( drawID < mesh.indirect.count ) cmd = drawCommands[drawID];
					cmd.vertices = 0; cmd.indices = 0; cmd.vertexID = 0; cmd.indexID = 0;
					ctx->updatedCommands.emplace_back(std::make_pair(drawID, cmd));
				}
			}

			std::sort(activeDraws.begin(), activeDraws.end(), [](const ActiveDraw& a, const ActiveDraw& b) {
				return a.fileVertexID < b.fileVertexID;
			});

			for ( auto& active : activeDraws ) {
				auto& lod = primitives[active.drawID].lod.levels[active.lodLevel];
				if ( lod.indices > 0 ) {
					for ( auto& [bufID, stride] : uniqueIndexBuffers ) {
						ctx->bufferSizes[bufID] += lod.indices * stride;
					}
				}
				if ( lod.vertices > 0 ) {
					for ( auto& [bufID, stride] : uniqueVertexBuffers ) {
						ctx->bufferSizes[bufID] += lod.vertices * stride;
					}
				}
			}

			for ( auto& [bufID, size] : ctx->bufferSizes ) {
				if ( size > 0 ) {
					ctx->completedBuffers[bufID].resize(size);
				}
			}

			int totalReads = work.needsBvhLoad ? 1 : 0;
			for ( auto& active : activeDraws ) {
				if ( !active.canReuse ) {
					auto& lod = primitives[active.drawID].lod.levels[active.lodLevel];
					if ( lod.indices > 0 ) totalReads += uniqueIndexBuffers.size();
					if ( lod.vertices > 0 ) totalReads += uniqueVertexBuffers.size();
				}
			}

			ctx->pendingReads.store(totalReads);

			uf::stl::unordered_map<size_t, size_t> bufferWriteOffsets;
			if ( work.needsBvhLoad && totalReads > 0 ) {
				ctx->bvhRawBuffer.resize( bvhStream.buffer.length );
				uf::asset::read( readQueue, bvhStream.buffer.filename, bvhStream.buffer.offset, bvhStream.buffer.length, ctx->bvhRawBuffer.data(), callbackStream );
			}

			for ( auto& active : activeDraws ) {
				auto& lod = primitives[active.drawID].lod.levels[active.lodLevel];

				pod::DrawCommand cmd = {};
				if ( active.drawID < mesh.indirect.count ) {
					cmd = drawCommands[active.drawID];
				}
				cmd.vertices = lod.vertices;
				cmd.indices = lod.indices;
				cmd.vertexID = ctx->vertexCount;
				cmd.indexID = ctx->indexCount;
				ctx->updatedCommands.emplace_back(std::make_pair(active.drawID, cmd));

				if ( active.canReuse ) {
					for ( auto& [bufID, stride] : uniqueVertexBuffers ) {
						size_t oldOffset = active.oldCmd.vertexID * stride;
						size_t newOffset = bufferWriteOffsets[bufID];
						size_t byteCount = lod.vertices * stride;
						if ( byteCount > 0 ) {
							uf::stl::memcpy(ctx->completedBuffers[bufID].data() + newOffset, mesh.buffers[bufID].data() + oldOffset, byteCount);
							bufferWriteOffsets[bufID] += byteCount;
						}
					}
					for ( auto& [bufID, stride] : uniqueIndexBuffers ) {
						size_t oldOffset = active.oldCmd.indexID * stride;
						size_t newOffset = bufferWriteOffsets[bufID];
						size_t byteCount = lod.indices * stride;
						if ( byteCount > 0 ) {
							uf::stl::memcpy(ctx->completedBuffers[bufID].data() + newOffset, mesh.buffers[bufID].data() + oldOffset, byteCount);
							bufferWriteOffsets[bufID] += byteCount;
						}
					}
				} else {
					auto dispatchRead = [&](const auto& uniqueBuffers, uint32_t count, uint32_t id) {
						if ( count == 0 ) return;

						for ( auto& [bufID, stride] : uniqueBuffers ) {
							size_t readBytes = count * stride;
							size_t writeOffset = bufferWriteOffsets[bufID];

							uint8_t* destPtr = ctx->completedBuffers[bufID].data() + writeOffset;
							auto& region = meshStream.buffers[bufID];

							uf::asset::read( readQueue, region.filename, region.offset + (id * stride), readBytes, destPtr, callbackStream );
							bufferWriteOffsets[bufID] += readBytes;
						}
					};

					dispatchRead(uniqueIndexBuffers, lod.indices, lod.indexID);
					dispatchRead(uniqueVertexBuffers, lod.vertices, lod.vertexID);
				}

				ctx->vertexCount += lod.vertices;
				ctx->indexCount  += lod.indices;
			}

			if ( totalReads == 0 ) {
				uf::thread::queue( uf::thread::mainThreadName, finalizeStream );
			}
		} else if ( work.needsFullLoad || work.needsBvhLoad ) {
			begin();
			ctx->meshID = meshID;
			ctx->deps = std::move(work.dependentNodes);

			uf::stl::vector<size_t> buffersToLoad;
			if ( work.needsFullLoad ) {
				uf::stl::unordered_set<size_t> processedBuffers;
				auto collectAttributes = [&](const auto& attributes) {
					for ( auto& attr : attributes ) {
						if ( processedBuffers.count(attr.buffer) ) continue;
						if ( mesh.buffers[attr.buffer].empty() && !meshStream.buffers.empty() ) {
							buffersToLoad.emplace_back(attr.buffer);
							processedBuffers.insert(attr.buffer);
						}
					}
				};
				collectAttributes(mesh.index.attributes);
				collectAttributes(mesh.vertex.attributes);
			}

			int totalReads = buffersToLoad.size() + (work.needsBvhLoad ? 1 : 0);
			ctx->pendingReads.store(totalReads);

			if ( totalReads > 0 ) {
				for ( size_t bufID : buffersToLoad ) {
					ctx->completedBuffers[bufID].resize(meshStream.buffers[bufID].length);
				}
				if ( work.needsBvhLoad ) {
					ctx->bvhRawBuffer.resize(graph.streams.bvhs[key].buffer.length);
				}

				for ( size_t bufID : buffersToLoad ) {
					auto& region = meshStream.buffers[bufID];
					uf::asset::read( readQueue, region.filename, region.offset, region.length, ctx->completedBuffers[bufID].data(), callbackLoad );
				}

				if ( work.needsBvhLoad ) {
					uf::asset::read( readQueue, bvhStream.buffer.filename, bvhStream.buffer.offset, bvhStream.buffer.length, ctx->bvhRawBuffer.data(), callbackLoad );
				}

			} else {
				uf::thread::queue( uf::thread::mainThreadName, finalizeFullLoad );
			}
		} else if ( work.needsFallbackBinding ) {
			uf::thread::queue( uf::thread::mainThreadName, [&graph, deps = std::move(work.dependentNodes)]() {
				for ( auto nodeID : deps ) uf::graph::reload( graph, graph.nodes[nodeID] );
			});
		}
	}

	uf::asset::processIO( readQueue, true, false ); // async, wait
}

void uf::graph::reload() {
	switch ( uf::graph::storageMode ) {
		case pod::Graph::Storage::SCENE: {
			auto& storage = uf::scene::getCurrentScene().getComponent<pod::Graph::Storage>();
			storage.stale = true;
		}
		case pod::Graph::Storage::GLOBAL:
		default: {
			uf::graph::globalStorage.stale = true;
		}
	}
}
