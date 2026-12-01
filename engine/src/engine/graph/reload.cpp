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
#include "../ext/voxelizer/behavior.h" // yucky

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

#include "graph_internal.h"

using namespace graphdetail;

void uf::graph::reload( pod::Graph& graph, pod::Node& node ) {
	auto& scene = uf::scene::getCurrentScene();
	auto& storage = uf::graph::getStorage( graph );
	auto& graphMetadataJson = graph.metadata;

	auto& entity = node.entity->as<uf::Object>();
	auto& metadataJson = entity.getComponent<uf::Serializer>();
	auto& primitives = storage.primitives.map[graph.primitives[node.mesh]];
	auto& tag = node.metadata["tag"];

	auto meshName = graph.meshes[node.mesh];
	auto& mesh = storage.meshes.map[meshName];

	bool graphicOwner = graphMetadataJson["renderer"]["render"].as<bool>();
	// (every node of a skinned graph draws for itself: a model that is one character. A graph with skinned objects among many that are not, a map with creatures in it, says `shared skins`: its instances of one mesh are one draw as any, and each has its own joints)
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
				storage.stale = true;
			}
		} else {
			uf::graph::initializeGraphics( graph, entity, mesh, primitives );
		}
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

	pod::Vector3f controllerPosition = {};
	auto& controller = scene.getController();

	if ( controller.getUid() != scene.getUid() ) {
		auto& controllerTransform = controller.getComponent<pod::Transform<>>();
		controllerPosition = controllerTransform.position;
	} else if ( 0 <= graph.settings.stream.player ) {
		auto& node = graph.nodes[graph.settings.stream.player];
		controllerPosition = node.transform.position;
	}

	uf::stl::unordered_map<int32_t, TextureDescriptor> textureDescriptors;
	uf::stl::unordered_map<int32_t, uf::stl::vector<int32_t>> textureDeps;

	static bool executing = false;
	if ( executing ) {
		return;
	}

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

	auto registerTexture = [&](int32_t textureID, bool isSRGB, bool visible, int32_t nodeIndex) {
		if ( !(0 <= textureID && textureID < graph.textures.size() ) ) return;
		auto& texture = storage.textures[graph.textures[textureID]];
		if ( !(0 <= texture.index && texture.index < graph.images.size() ) ) return;
		auto& image = storage.images[graph.images[texture.index]].handle;
		auto& desc = textureDescriptors[textureID];
		desc.srgb = isSRGB;
		desc.references += visible ? 1 : 0;
		desc.layers = image.layers;
		textureDeps[textureID].emplace_back(nodeIndex);
	};

	for ( auto& node : graph.nodes ) {
		if ( !(0 <= node.mesh && node.mesh < graph.meshes.size()) ) continue;
		if ( !node.entity ) continue;

		bool isStreamable = false;
		float radius = graph.settings.stream.radius;
		float radiusSquared = radius * radius;

		auto& entity = node.entity->as<uf::Object>();
		auto& transform = entity.getComponent<pod::Transform<>>();
		auto model = uf::transform::model( transform );

		auto meshName = graph.meshes[node.mesh];
		auto& mesh = storage.meshes.map[meshName];
		auto& meshStream = graph.streams.meshes[meshName];
		auto& primitives = storage.primitives.map[graph.primitives[node.mesh]];

		if ( node.index == graph.settings.stream.world ) isStreamable = true;
		if ( !isStreamable || meshStream.buffers.empty() ) radius = 0;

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

		if ( radius > 0 && mesh.indirect.count && mesh.indirect.count <= primitives.size() ) {
			float closestDistance = std::numeric_limits<float>::max();
			size_t closestDrawID = 0;
			bool found = false;

			for ( size_t drawID = 0; drawID < primitives.size(); ++drawID ) {
				auto& primitive = primitives[drawID];
				pod::Vector3f center = uf::matrix::multiply( model, primitive.instance.bounds.center, 1.0f );
				float distanceSquared = uf::vector::distanceSquared( center, controllerPosition );

				if ( distanceSquared < closestDistance ) {
					closestDistance = distanceSquared;
					closestDrawID = drawID;
				}

				if ( distanceSquared <= radiusSquared ) {
					found = true;
					int8_t lodLevel = 0;
					float distRatio = distanceSquared / radiusSquared;
					if ( distRatio > 0.6f )   lodLevel = 3;
					else if ( distRatio > 0.3f ) lodLevel = 2;
					else if ( distRatio > 0.1f ) lodLevel = 1;

					while ( lodLevel > 0 && primitive.lod.levels[lodLevel].indices == 0 ) lodLevel--;

					if ( work.queuedLODs[drawID] < lodLevel ) {
						work.queuedLODs[drawID] = lodLevel;
					}
				}
			}

			if ( !found ) {
				if ( work.queuedLODs[closestDrawID] < 3 ) work.queuedLODs[closestDrawID] = 3;
			}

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

			if ( buffersEmpty ) work.needsFullLoad = true;
			else if ( needsGraphicBinding ) work.needsFallbackBinding = true;
		}

		if ( graph.settings.stream.textures ) {
			for ( auto& primitive : primitives ) {
				bool visible = primitive.drawCommand.instances > 0;

				registerTexture(primitive.instance.lightmapID, false, visible, node.index);
				registerTexture(primitive.instance.cubemapID, false, visible, node.index);

				const auto matID = primitive.instance.materialID;
				if ( 0 <= matID && matID < graph.materials.size()  ) {
					auto& material = storage.materials[graph.materials[matID]];
					registerTexture(material.indexAlbedo, true, visible, node.index);
					registerTexture(material.indexNormal, true, visible, node.index);
					registerTexture(material.indexEmissive, true, visible, node.index);
					registerTexture(material.indexOcclusion, true, visible, node.index);
					registerTexture(material.indexMetallicRoughness, true, visible, node.index);
					registerTexture(material.indexCubemap, true, visible, node.index);
				}
			}
		}
	}

	graph.settings.stream.hash = newHash;
	storage.stale = true;

	struct LoadTextureContext {
		int32_t imageID;
		uf::stl::string formatHint;
		uf::stl::vector<int32_t> deps;
		pod::Image image;
	};

	for ( auto& [ imageID, descriptor ] : textureDescriptors ) {
		auto& key = graph.images[imageID];
		auto& image = storage.images[key].data;
		auto& texture = storage.images[key].handle;
		bool visible = descriptor.references > 0;
		auto ctx = std::make_shared<LoadTextureContext>();

		if ( visible && (!texture.generated() || texture.aliased) ) {
			if ( !image.getPixels().empty() ) continue;

			auto& imgStream = graph.streams.images[key];
			size_t readLen = imgStream.buffer.length > 0 ? imgStream.buffer.length : uf::io::size(imgStream.buffer.filename);
			if ( readLen <= 0 ) continue;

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

			ctx->imageID = imageID;
			ctx->formatHint = uf::io::extension(image.getFilename());
			ctx->deps = std::move( textureDeps[imageID] );
			if ( imgStream.buffer.filename.find(".dtex") != uf::stl::string::npos ) ctx->formatHint = "dtex";

			uf::asset::read( readQueue, imgStream.buffer.filename, imgStream.buffer.offset, readLen, [ctx, &graph](uf::stl::vector<uint8_t>&& buffer) mutable {
				auto& storage = uf::graph::getStorage( graph );
				auto key = graph.images[ctx->imageID];

				uf::image::open( ctx->image, buffer, ctx->formatHint, false );
			#if UF_USE_OPENGL && !UF_ENV_DREAMCAST
				if ( key.starts_with("lightmap") ) convertLightmap( ctx->image );
			#endif

				uf::thread::queue( uf::thread::mainThreadName, [ctx, &graph]() mutable {
					auto& storage = uf::graph::getStorage( graph );
					auto key = graph.images[ctx->imageID];
					auto& texture = storage.images[key].handle;
					storage.images[key].data = std::move(ctx->image);

					texture.loadFromImage( storage.images[key].data );

					for ( int32_t nodeID : ctx->deps ) {
						auto& node = graph.nodes[nodeID];
						if ( node.entity && node.entity->hasComponent<uf::renderer::Graphic>() ) {
							if ( bindTextures( graph, node.entity->getComponent<uf::renderer::Graphic>() ) ) {
								uf::renderer::states::rebuild = true;
								storage.stale = true;
							}
						}
					}

				#if UF_ENV_DREAMCAST
					storage.images[key].data.clear();
				#endif
				});
			});
		} else if ( !visible && (texture.generated() && !texture.aliased) ) {
			image.clear();
			texture.destroy( true );
			texture.aliasTexture( uf::renderer::Texture2D::empty );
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
		auto finalizeStream = [ctx, &graph]() {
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
			// (what draws are loaded has changed: the slices of the static grid that are of them are made again)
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
			executing = false;
		};

		auto finalizeFullLoad = [ctx, &graph]() {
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
			// (the mesh is here now: what of it is static goes in the grid the shaders read of the world)
			uf::gi::meshChanged( graph, ctx->meshID );
		#endif

			for ( auto nodeID : ctx->deps ) {
				uf::graph::reload( graph, graph.nodes[nodeID] );
			}
			executing = false;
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

	if ( !readQueue.empty() ) {
		executing = true;
	}
/*
	// to-do: finish implementing
	if ( uf::renderer::settings::pipelines::vxgi ) {
		auto& scene = uf::scene::getCurrentScene();
	//	auto& metadataVxgi = // to-do: bind settings properly, can probably just fill it out with a dummy struct to test with for the moment
		struct {
			pod::Vector3f voxelSize = { 64, 64, 64 };
			size_t cascades = 256;
		} metadataVxgi;

		storage.regions.clear();
		struct RegionBounds {
			pod::Vector3f min = { std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max() };
			pod::Vector3f max = {-std::numeric_limits<float>::max(),-std::numeric_limits<float>::max(),-std::numeric_limits<float>::max() };
			bool initialized = false; // could probably just check if min/max are not max/-max'd
		};
		uf::stl::unordered_map<int32_t, RegionBounds> sectors;
		uf::stl::unordered_map<int32_t, uint32_t> indexMap;

		for ( auto& node : graph.nodes ) {
			if ( !(0 <= node.mesh && node.mesh < graph.meshes.size()) ) continue;
			if ( !node.entity ) continue;

			auto& entity = node.entity->as<uf::Object>();
			auto& transform = entity.getComponent<pod::Transform<>>();
			auto worldTransform = uf::transform::flatten( transform );
			auto model = uf::transform::model( transform );

			auto& key = graph.primitives[node.mesh];
			auto& primitives = storage.primitives.map[key];

			for ( auto& primitive : primitives ) {
				int32_t regionID = primitive.instance.lightmapID;
				if ( regionID < 0 ) continue;

				auto& bounds = primitive.instance.bounds;
				auto& sector = sectors[regionID];

				pod::Vector3f corners[8] = {
					{bounds.min.x, bounds.min.y, bounds.min.z},
					{bounds.max.x, bounds.min.y, bounds.min.z},
					{bounds.min.x, bounds.max.y, bounds.min.z},
					{bounds.max.x, bounds.max.y, bounds.min.z},
					{bounds.min.x, bounds.min.y, bounds.max.z},
					{bounds.max.x, bounds.min.y, bounds.max.z},
					{bounds.min.x, bounds.max.y, bounds.max.z},
					{bounds.max.x, bounds.max.y, bounds.max.z}
				};

				for ( int c = 0; c < 8; ++c ) {
					pod::Vector3f transformed = uf::matrix::multiply( model, corners[c], 1.0f );
					sector.min = uf::vector::min( sector.min, transformed );
					sector.max = uf::vector::max( sector.max, transformed );
				}
				sector.initialized = true;
			}
		}

		for ( auto& [regionID, sector] : sectors ) {
			if ( !sector.initialized ) continue;
			if ( indexMap.count(regionID) == 0 ) {
				uint32_t nextIndex = storage.regions.size();
				if ( nextIndex >= metadataVxgi.cascades ) continue;
				indexMap[regionID] = nextIndex;
			}

			float padding = 2.0f;
			pod::Region region = {};
			region.minBounds = sector.min - padding;
			region.maxBounds = sector.max + padding;
			region.size = metadataVxgi.voxelSize.x;
			region.index = indexMap[regionID];

			storage.regions.emplace_back( region );
			if ( storage.regions.size() >= metadataVxgi.cascades ) break;
		}

		storage.stale = true;
	}
*/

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
