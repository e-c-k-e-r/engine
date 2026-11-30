#include <uf/engine/graph/graph.h>
#include <uf/utils/debug/profile.h>
#include <uf/ext/gltf/gltf.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/math/physics/constraints.h>
#include <uf/utils/math/physics/common.h>
#include <uf/utils/mesh/grid.h>
#include <uf/utils/thread/thread.h>
#include <uf/utils/string/base64.h>
#include <uf/utils/graphic/graphic.h>
#include <uf/utils/camera/camera.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/memory/map.h>
#include <uf/ext/xatlas/xatlas.h>
#include <uf/ext/ffx/fsr.h>

#include <uf/engine/ext.h>

#include <deque>

namespace {
	uf::stl::string keyedID( size_t id ) {
		return FMT_FORMAT("{}", id);
	}

	// lazy load animations if requested
	void loadAnimation( pod::Graph& graph, const uf::stl::string& name ) {
		auto& storage = uf::graph::getStorage( graph );

		if ( storage.animations.map.count(name) == 0 ) return;
		if ( graph.streams.animations.count(name) == 0 ) return;

		auto& animation = storage.animations.map[name];
		auto& animStream = graph.streams.animations[name];


		uf::asset::Read::container_t queue;
		for ( size_t i = 0; i < animation.samplers.size(); ++i ) {
			auto& sampler = animation.samplers[i];
			auto& stream = animStream.samplers[i];

			if ( !sampler.inputs.empty() ) continue;

			if ( stream.inputs.length > 0 ) {
				sampler.inputs.resize( stream.inputs.length / sizeof(float) );
				uf::asset::read( queue, stream.inputs.filename, stream.inputs.offset, stream.inputs.length, (uint8_t*)(sampler.inputs.data()) );
			}

			if ( stream.outputs.length > 0 ) {
				sampler.outputs.resize( stream.outputs.length / sizeof(pod::Vector4f) );
				uf::asset::read( queue, stream.outputs.filename, stream.outputs.offset, stream.outputs.length, (uint8_t*)(sampler.outputs.data()) );
			}
		}

		uf::asset::processIO( queue );
	}

	void unloadAnimation( pod::Graph& graph, const uf::stl::string& name ) {
		auto& storage = uf::graph::getStorage( graph );

		if ( storage.animations.map.count(name) == 0 ) return;
		auto& animation = storage.animations.map[name];

		for ( auto& sampler : animation.samplers ) {
			sampler.inputs.clear();
			sampler.outputs.clear();
		#if UF_ENV_DREAMCAST
			sampler.inputs.shrink_to_fit();
			sampler.outputs.shrink_to_fit();
		#endif
		}
	}

	// graph.nodes is indexed by the glTF node index (gltf.cpp: nodes.resize(model.nodes.size()), animation channels target the same indices),
	// so node 0 is an ordinary node and the scene root is the separate graph.root (index -1); anything out of range reads as the root
	inline bool validNode( const pod::Graph& graph, int32_t index ) {
		return 0 <= index && (size_t) index < graph.nodes.size();
	}
	pod::Matrix4f localMatrix( const pod::Graph& graph, int32_t index ) {
		auto& node = ::validNode( graph, index ) ? graph.nodes[index] : graph.root;
		auto& transform = node.transform;
		return
			uf::matrix::translate( uf::matrix::identity(), transform.position ) *
			uf::quaternion::matrix(transform.orientation) *
			uf::matrix::scale( uf::matrix::identity(), transform.scale );
	}
	pod::Matrix4f worldMatrix( const pod::Graph& graph, int32_t index ) {
		pod::Matrix4f matrix = ::localMatrix( graph, index );
		auto& node = ::validNode( graph, index ) ? graph.nodes[index] : graph.root;
		int32_t parent = node.parent;
		// the step limit only guards against a parent cycle in malformed data
		for ( size_t steps = 0; ::validNode( graph, parent ) && steps < graph.nodes.size(); ++steps ) {
			matrix = ::localMatrix( graph, parent ) * matrix;
			parent = graph.nodes[parent].parent;
		}
		return matrix;
	}
}

namespace {
	// The world matrices of a graph's nodes for one pass over its skins: each node's is made once, from its parent's, where `worldMatrix` walked every joint's whole chain of parents (a human's joints are a dozen
	// deep, so each matrix was made ten times over), and the armature's inverse, which only a ragdoll's joints want, once. The scratch is the thread's, so a graph that is ticked on a worker has its own
	struct WorldMatrices {
		pod::Graph& graph;
		uf::stl::vector<pod::Matrix4f>& matrices;
		uf::stl::vector<uint32_t>& made; // the pass a node's matrix was made in
		uint32_t pass;
		bool hasArmature = false;
		pod::Matrix4f invArmature;

		// (kept between passes, not cleared as STATIC_THREAD_LOCAL does: the point is that they are not made again)
	#if UF_ENV_DREAMCAST
		#define UF_SCRATCH static
	#else
		#define UF_SCRATCH static thread_local
	#endif
		static uf::stl::vector<pod::Matrix4f>& scratchMatrices() { UF_SCRATCH uf::stl::vector<pod::Matrix4f> v; return v; }
		static uf::stl::vector<uint32_t>& scratchMade() { UF_SCRATCH uf::stl::vector<uint32_t> v; return v; }
		static uf::stl::vector<int32_t>& scratchChain() { UF_SCRATCH uf::stl::vector<int32_t> v; return v; }
		static uint32_t& passes() { UF_SCRATCH uint32_t v = 0; return v; }
	#undef UF_SCRATCH

		WorldMatrices( pod::Graph& g ) : graph( g ), matrices( scratchMatrices() ), made( scratchMade() ) {
			if ( matrices.size() < graph.nodes.size() ) { matrices.resize( graph.nodes.size() ); made.resize( graph.nodes.size(), 0 ); }
			if ( ++passes() == 0 ) { std::fill( made.begin(), made.end(), 0 ); passes() = 1; } // (the count wrapped: nothing is from this pass)
			pass = passes();
		}
		// the world matrix of a node (what `::worldMatrix` is): its parents' each made once
		const pod::Matrix4f& of( int32_t index ) {
			if ( !::validNode( graph, index ) ) { root = ::localMatrix( graph, index ); return root; }
			if ( made[index] == pass ) return matrices[index];
			// (up to the nearest parent that is made, or the top: the step limit only guards against a parent cycle in malformed data)
			auto& chain = scratchChain();
			chain.clear();
			int32_t at = index;
			while ( ::validNode( graph, at ) && made[at] != pass && chain.size() <= graph.nodes.size() ) { chain.emplace_back( at ); at = graph.nodes[at].parent; }
			while ( !chain.empty() ) {
				const int32_t node = chain.back();
				chain.pop_back();
				const int32_t parent = graph.nodes[node].parent;
				matrices[node] = ::validNode( graph, parent ) && made[parent] == pass ? matrices[parent] * ::localMatrix( graph, node ) : ::localMatrix( graph, node );
				made[node] = pass;
			}
			return matrices[index];
		}
		const pod::Matrix4f& armature() { // the inverse of the entity's matrix that the graph is on
			if ( !hasArmature ) {
				hasArmature = true;
				invArmature = uf::matrix::identity();
				if ( graph.root.entity && graph.root.entity->hasComponent<pod::Transform<>>() ) {
					auto armTf = uf::transform::flatten( graph.root.entity->getComponent<pod::Transform<>>() );
					invArmature = uf::matrix::inverse( uf::transform::model( armTf ) );
				}
			}
			return invArmature;
		}
		pod::Matrix4f root;
	};

	void updateSkin( pod::Graph& graph, pod::Node& node, WorldMatrices& worlds );
}

namespace {
	// puts the nodes where an animation has them at its time. It looks for the keys it is between, where the queue's walks all of them: a clip of a hundred and fifty frames on dozens of tracks, for each creature of a map, every tick
	void sample( pod::Graph& graph, pod::Animation& animation ) {
		for ( auto& channel : animation.channels ) {
			if ( !::validNode( graph, channel.node ) || channel.sampler >= animation.samplers.size() ) continue;
			auto& sampler = animation.samplers[channel.sampler];
			const size_t count = std::min( sampler.inputs.size(), sampler.outputs.size() );
			if ( count == 0 || sampler.interpolator != "LINEAR" ) continue;
			size_t hi = count > 1 ? std::clamp<size_t>( std::upper_bound( sampler.inputs.begin(), sampler.inputs.begin() + count, animation.cur ) - sampler.inputs.begin(), 1, count - 1 ) : 0;
			const size_t lo = hi > 0 ? hi - 1 : 0;
			const float span = sampler.inputs[hi] - sampler.inputs[lo];
			const float a = span > 0.0f ? std::clamp( ( animation.cur - sampler.inputs[lo] ) / span, 0.0f, 1.0f ) : 0.0f;
			auto& transform = graph.nodes[channel.node].transform;
			if ( channel.path == "translation" ) transform.position = uf::vector::mix( sampler.outputs[lo], sampler.outputs[hi], a );
			else if ( channel.path == "rotation" ) transform.orientation = uf::quaternion::normalize( uf::quaternion::slerp( sampler.outputs[lo], sampler.outputs[hi], a ) );
			else if ( channel.path == "scale" ) transform.scale = uf::vector::mix( sampler.outputs[lo], sampler.outputs[hi], a );
		}
	}

	void updatePlayers( pod::Graph& graph, float delta ) {
		if ( graph.players.empty() ) return;
		auto& storage = uf::graph::getStorage( graph );
		for ( auto& player : graph.players ) {
			auto it = storage.animations.map.find( player.name );
			if ( it == storage.animations.map.end() ) continue;
			auto& animation = it->second;
			animation.cur += delta * player.speed;
			if ( animation.end > 0.0f ) animation.cur = player.loop ? std::fmod( animation.cur, animation.end ) : std::min( animation.cur, animation.end );
			::sample( graph, animation );
			// (its joints are made again: they are not where they were)
			if ( 0 <= player.skin && player.skin < (int32_t) graph.skins.size() ) storage.skins[graph.skins[player.skin]].settled = false;
		}
	}
}

pod::Node* uf::graph::find( pod::Graph& graph, int32_t index ) {
	return 0 <= index && index < graph.nodes.size() ? &graph.nodes[index] : NULL;
}
pod::Node* uf::graph::find( pod::Graph& graph, const uf::stl::string& name ) {
	for ( auto& node : graph.nodes ) if ( node.name == name ) return &node;
	return NULL;
}

void uf::graph::override( pod::Graph& graph ) {
	auto& storage = uf::graph::getStorage( graph );

	graph.settings.animations.override.a = 0;
	graph.settings.animations.override.map.clear();
	bool toNeutralPose = graph.sequence.empty();
	// store every node's current transform
	for ( auto& node : graph.nodes ) {
		graph.settings.animations.override.map[node.index].first = node.transform;
		graph.settings.animations.override.map[node.index].second = node.transform;
		if ( toNeutralPose ) {
			graph.settings.animations.override.map[node.index].second.position = { 0, 0, 0 };
			graph.settings.animations.override.map[node.index].second.orientation = { 0, 0, 0, 1 };
			graph.settings.animations.override.map[node.index].second.scale = { 1, 1, 1 };
		}
	}
	// set our destination transform per node
	if ( !toNeutralPose ) {
		uf::stl::string name = graph.sequence.front();
		pod::Animation& animation = storage.animations.map[name];

		// load animation data
		// if ( animation.channels.empty() || animation.samplers.empty() ) ::loadAnimation( graph, name );
		if ( !animation.samplers.empty() && animation.samplers[0].inputs.empty() ) {
			::loadAnimation( graph, name );
		}

		for ( auto& channel : animation.channels ) {
			auto& override = graph.settings.animations.override.map[channel.node];
			auto& sampler = animation.samplers[channel.sampler];
			if ( sampler.interpolator != "LINEAR" ) continue;
			for ( size_t i = 0; i + 1 < sampler.inputs.size() && i + 1 < sampler.outputs.size(); ++i ) { // was `size() - 1`: an empty sampler wraps the bound to SIZE_MAX and the walk runs off the buffer
				if ( !(animation.start >= sampler.inputs[i] && animation.start <= sampler.inputs[i+1]) ) continue;
				if ( channel.path == "translation" ) {
					override.second.position = sampler.outputs[i];
				} else if ( channel.path == "rotation" ) {
					override.second.orientation = uf::quaternion::normalize( sampler.outputs[i] );
				} else if ( channel.path == "scale" ) {
					override.second.scale = sampler.outputs[i];
				}
			}
		}
	}
}

void uf::graph::animate( pod::Graph& graph, const uf::stl::string& _name, float speed, bool immediate ) {
	auto& storage = uf::graph::getStorage( graph );

	if ( !uf::graph::skinned( graph ) ) return;
	uf::stl::string key = graph.metadata["key"].as<uf::stl::string>("");
	if ( key != "" ) key += ":";
	uf::stl::string name = key + _name;

	if ( storage.animations.map.count( name ) == 0 ) {
		::loadAnimation( graph, name );
	}
	if ( storage.animations.map.count( name ) > 0 ) {
		auto& animation = storage.animations.map[name];

		if ( !animation.samplers.empty() && animation.samplers[0].inputs.empty() ) {
			::loadAnimation( graph, name );
		}

		// if already playing, ignore it
		if ( !graph.sequence.empty() && graph.sequence.front() == name ) return;
		if ( immediate ) {
			while ( !graph.sequence.empty() ) {
				// unload
				if ( graph.settings.stream.animations ) ::unloadAnimation( graph, graph.sequence.front() );
				graph.sequence.pop();
			}
		}
		bool empty = graph.sequence.empty();
		graph.sequence.emplace(name);
		if ( empty ) uf::graph::override( graph );
		graph.settings.animations.speed = speed;
	}
	updateAnimation( graph, 0 );
}

void uf::graph::updateAnimation( pod::Graph& graph, float delta ) {
	// update our instances
	auto& storage = uf::graph::getStorage( graph );

	// no skins
	if ( !uf::graph::skinned( graph ) ) {
		return;
	}

	if ( graph.sequence.empty() ) goto UPDATE;
	if ( graph.settings.animations.override.a >= 0 ) goto OVERRIDE;
	{ UF_PROFILE_ZONE("graph: sample");
		uf::stl::string name = graph.sequence.front();
		pod::Animation* animation = &storage.animations.map[name]; // &graph.animations[name];
		animation->cur += delta * graph.settings.animations.speed; // * graph.settings.animations.override.speed;
		if ( animation->end < animation->cur ) {
			animation->cur = graph.settings.animations.loop ? animation->cur - animation->end : 0;
			// go-to next animation
			if ( !graph.settings.animations.loop ) {
				// unload
				if ( graph.settings.stream.animations ) ::unloadAnimation( graph, graph.sequence.front() );
				graph.sequence.pop();

				// out of animations, set to neutral pose
				if ( graph.sequence.empty() ) {
					uf::graph::override( graph );
					goto OVERRIDE;
				}
				name = graph.sequence.front();
				animation = &storage.animations.map[name]; // &graph.animations[name];
			}
		}

		// load animation data
		// if ( animation->channels.empty() || animation->samplers.empty() ) ::loadAnimation( graph, name );

		::sample( graph, *animation ); // (it looks for the keys it is between by a search, where this walked every one of every channel)
		goto UPDATE;
	}
OVERRIDE:
	for ( auto pair : graph.settings.animations.override.map ) {
		graph.nodes[pair.first].transform.position = uf::vector::mix( pair.second.first.position, pair.second.second.position, graph.settings.animations.override.a );
		graph.nodes[pair.first].transform.orientation = uf::quaternion::normalize( uf::quaternion::slerp(pair.second.first.orientation, pair.second.second.orientation, graph.settings.animations.override.a) );
		graph.nodes[pair.first].transform.scale = uf::vector::mix( pair.second.first.scale, pair.second.second.scale, graph.settings.animations.override.a );
	}
	// finished our overrided interpolation, clear it
	if ( (graph.settings.animations.override.a += delta * graph.settings.animations.override.speed) >= 1 ) {
		graph.settings.animations.override.a = -std::numeric_limits<float>::max();
		graph.settings.animations.override.map.clear();
	}
UPDATE:
	{ UF_PROFILE_ZONE("graph: players");
		::updatePlayers( graph, delta );
	}
	{ UF_PROFILE_ZONE("graph: rig");
		uf::graph::solveRig( graph, delta );
	}
	{ UF_PROFILE_ZONE("graph: joints");
		WorldMatrices worlds( graph );
		for ( auto& node : graph.nodes ) ::updateSkin( graph, node, worlds );
	}
}
void uf::graph::updateAnimation( pod::Graph& graph, pod::Node& node ) {
	WorldMatrices worlds( graph );
	::updateSkin( graph, node, worlds );
}

namespace {
	// the joints of a node's skin: each is the node's inverse world matrix, the joint's world matrix, and the joint's inverse bind matrix
	void updateSkin( pod::Graph& graph, pod::Node& node, WorldMatrices& worlds ) {
		if ( !( 0 <= node.skin && node.skin < graph.skins.size() ) ) return;
		auto& storage = uf::graph::getStorage( graph );
		auto& skinName = graph.skins[node.skin];
		auto& skin = storage.skins[skinName];
		if ( skin.posed && skin.settled ) return; // (a pose does not move)

		const pod::Matrix4f inverseTransform = uf::matrix::inverse( worlds.of( node.index ) );
		auto objectKeyName = ::keyedID(node.object);
		auto& joints = storage.joints[objectKeyName];
		joints.resize( skin.joints.size() );
		const bool posed = skin.posed || graph.rig.active || graph.settings.animations.override.a >= 0 || !graph.sequence.empty();
		for ( size_t i = 0; i < skin.joints.size(); ++i ) {
			auto nodeID = skin.joints[i];
			auto& joint = graph.nodes[nodeID];

			// (a ragdoll's joint that has no body of its own, a finger, goes with the one it hangs from, through its entity)
			bool ragdolled = joint.entity && ( joint.entity->hasComponent<pod::PhysicsBody>() || graph.flags.ragdolled );
			if ( ragdolled ) {
				auto transform = uf::transform::flatten( joint.entity->getComponent<pod::Transform<>>() );
				joints[i] = inverseTransform * ( worlds.armature() * uf::transform::model( transform ) ) * skin.inverseBindMatrices[i];
			} else if ( posed ) {
				joints[i] = inverseTransform * worlds.of( nodeID ) * skin.inverseBindMatrices[i];
			} else {
				joints[i] = uf::matrix::identity();
			}
		}
		if ( skin.posed ) skin.settled = true;
	}
}

// separate function in the event something later might need it
uf::stl::vector<pod::Bone> uf::graph::collectBones( const pod::Graph& graph, const pod::Node& node ) {
	auto& storage = uf::graph::getStorage( graph );
	auto& name = graph.skins[node.skin];
	auto& skin = storage.skins[name];

	uf::stl::vector<pod::Bone> bones( graph.nodes.size() );
	for ( auto i = 0; i < skin.joints.size(); ++i ) {
		auto nodeID = skin.joints[i];
		auto& node = graph.nodes[nodeID];
		if ( node.parent < 0 ) continue;
		auto& parent = graph.nodes[node.parent];

		auto tA = uf::transform::flatten( parent.transform );
		auto tB = uf::transform::flatten( node.transform );

		bones[nodeID] = pod::Bone{ tA.position, tB.position };
	}
	return bones;
}
uf::stl::vector<pod::OBB> uf::graph::obbFromSkin( const pod::Graph& graph, const pod::Node& node ) {
	const float wThresold = 0.15f;

	auto& storage = uf::graph::getStorage( graph );
	auto& meshName = graph.meshes[node.mesh];
	auto& skinName = graph.skins[node.skin];
	
	auto& skin = storage.skins[skinName];
	auto& mesh = storage.meshes[meshName];

	uf::stl::vector<pod::AABB> aabbs(skin.joints.size(), {
		pod::Vector3f{ FLT_MAX, FLT_MAX, FLT_MAX },
		pod::Vector3f{-FLT_MAX,-FLT_MAX,-FLT_MAX }
	});

	// iterate through mesh to fetch attributes
	for ( const auto& view : mesh.buffer_views ) {
		auto posView	= view["position"];
		auto jointsView = view["joints"];
		auto weightView = view["weights"];

		for ( auto i = 0; i < view.vertex.count; ++i ) {
			auto pos = uf::mesh::fetchVertex( view, posView, i );
			auto joints = uf::mesh::fetchVertexAttribute<pod::Vector4us>( view, jointsView, i );
			auto weights = uf::mesh::fetchVertexAttribute<pod::Vector4f>( view, weightView, i );

			int bestW = -1;
			float maxWeight = 0.0f;
			for ( auto w = 0; w < 4; ++w ) {
				if ( weights[w] > maxWeight ) {
					maxWeight = weights[w];
					bestW = w;
				}
			}

			if ( bestW != -1 ) {
				float weight = weights[bestW];
				uint16_t jointID = joints[bestW];

				// transform from mesh => bone space
				pod::Vector3f localPos = uf::matrix::multiply( skin.inverseBindMatrices[jointID], pos );

				aabbs[jointID].min = uf::vector::min( aabbs[jointID].min, localPos );
				aabbs[jointID].max = uf::vector::max( aabbs[jointID].max, localPos );
			}
		}
	}

	uf::stl::vector<pod::OBB> bounds(skin.joints.size());
	for ( auto i = 0; i < skin.joints.size(); ++i ) {
		auto& aabb = aabbs[i];
		bounds[i] = pod::OBB{
			.center = (aabb.max + aabb.min) * 0.5f,
			.extent = uf::vector::abs(aabb.max - aabb.min) * 0.5f,
		};
	}
	return bounds;
}

namespace {
	// The capsule of a limb, in the space of its joint: the segment its cylinder covers and how thick it is (the two caps come on top of the segment).
	// (A joint's vertices are the part of the skin beyond it, towards its children: that is the limb it moves, so that is what its body is.)
	struct LimbShape {
		pod::Vector3f start = {}, end = {};
		float radius = 0.0f;
		bool skinned = false; // some of the mesh follows this joint: one that has none gets a body that collides with nothing
	};

	// How much of its speed a limb leaves a floor with. VPhysics gives each surface an elasticity (what fraction of its energy a body keeps in an impact: surfaceproperties.txt, flesh has the default 0.25, and the
	// two bodies' are multiplied), which is a speed of its square root: a ragdoll on concrete (0.2) thuds back at about a fifth of the speed it landed with. The speed is what this engine's restitution is, and the
	// contact takes the smaller of the two bodies' (the floor has its own), so the limb says its own side of it
	float restitutionOf( const uf::stl::string& surfaceprop ) {
		static const uf::stl::unordered_map<uf::stl::string, float> elasticity = {
			{ "player", 0.001f }, { "wood", 0.1f }, { "solidmetal", 0.1f }, { "ice", 0.1f }, { "concrete", 0.2f }, { "rubber", 0.2f }, { "tile", 0.3f }, { "carpet", 0.01f }, { "dirt", 0.01f }, { "metal", 0.25f },
		};
		auto it = elasticity.find( surfaceprop );
		return std::sqrt( it != elasticity.end() ? it->second : 0.25f ); // (flesh and everything else: the default)
	}

	// The meshes of the hulls a model's ragdoll is made of (they are what its bodies' colliders point at, so they live as long as the program: one for each joint of each model, however many of it there are)
	uf::Mesh* hullMesh( const uf::stl::string& key, ext::json::Value& hull, const pod::Vector3f& center ) {
		static std::deque<uf::Mesh> meshes;
		static uf::stl::unordered_map<uf::stl::string, uf::Mesh*> found;
		auto it = found.find( key );
		if ( it != found.end() ) return it->second;

		uf::stl::vector<pod::Vertex_3F2F> vertices;
		const size_t count = hull["points"].size() / 3;
		for ( size_t i = 0; i < count; ++i ) {
			pod::Vector3f p = { hull["points"][i * 3 + 0].as<float>(), hull["points"][i * 3 + 1].as<float>(), hull["points"][i * 3 + 2].as<float>() };
			vertices.emplace_back( pod::Vertex_3F2F{ p - center, pod::Vector2f{} } );
		}
		uf::stl::vector<uint16_t> indices;
		for ( size_t i = 0; i < hull["indices"].size(); ++i ) indices.emplace_back( (uint16_t) hull["indices"][i].as<uint32_t>() );
		if ( vertices.size() < 4 || vertices.size() > 65535 || indices.size() < 12 ) return found[key] = NULL;

		auto& mesh = meshes.emplace_back();
		mesh.bind<pod::Vertex_3F2F, uint16_t>();
		mesh.insertVertices<pod::Vertex_3F2F>( vertices );
		mesh.insertIndices<uint16_t>( indices );
		mesh.updateDescriptor();
		return found[key] = &mesh;
	}

	// Which joints of a skin get a body, and which body each follows. Every joint has one, unless the model says (graph.metadata["ragdoll"]: what a loader that read a model's physics puts there):
	// a Source model's fingers and toes are not bodies, they go with the hand and the foot, and the skin on them is part of those bodies' shapes
	struct Rig {
		uf::stl::vector<bool> hasBody;	// per joint of the skin
		uf::stl::vector<int32_t> owner;	// the joint whose body it moves with: itself, or the nearest one above it that has one (-1 when there is none)
		uf::stl::vector<int32_t> parent;	// the joint whose body it hangs from: the nearest one above it that has a body (-1: the first)
		uf::stl::vector<pod::Vector3f> origin; // where each joint is in the pose the skin is made in (the inverse of its inverse bind matrix)
	};
	Rig makeRig( const pod::Graph& graph, const pod::Skin& skin, ext::json::Value described ) {
		Rig rig;
		const size_t count = skin.joints.size();

		uf::stl::vector<int32_t> jointOf( graph.nodes.size(), -1 );
		for ( size_t i = 0; i < count; ++i ) if ( 0 <= skin.joints[i] && skin.joints[i] < (int32_t) graph.nodes.size() ) jointOf[skin.joints[i]] = (int32_t) i;

		rig.hasBody.assign( count, true );
		ext::json::Value bodies = described["bodies"]; // (a copy: forEach wants one it may change)
		if ( ext::json::isArray( bodies ) && bodies.size() > 0 ) {
			uf::stl::unordered_set<uf::stl::string> named;
			ext::json::forEach( bodies, [&]( ext::json::Value& body ){ named.insert( body["name"].as<uf::stl::string>("") ); });
			size_t found = 0;
			for ( size_t i = 0; i < count; ++i ) {
				rig.hasBody[i] = named.count( graph.nodes[skin.joints[i]].name ) > 0;
				found += rig.hasBody[i] ? 1 : 0;
			}
			if ( found == 0 ) { // (none of the names is a joint of this skin: the description is not for it)
				UF_MSG_WARNING( "Ragdoll description names no joint of the skin, every joint gets a body" );
				rig.hasBody.assign( count, true );
			}
		}

		// the nearest joint above a node (itself included, or not) that has a body
		auto above = [&]( int32_t nodeID, bool includingSelf ) {
			for ( int32_t n = nodeID; 0 <= n && n < (int32_t) graph.nodes.size(); n = graph.nodes[n].parent ) {
				if ( n == nodeID && !includingSelf ) continue;
				int32_t j = jointOf[n];
				if ( j >= 0 && rig.hasBody[j] ) return j;
			}
			return (int32_t) -1;
		};
		rig.owner.resize( count );
		rig.parent.resize( count );
		rig.origin.resize( count );
		for ( size_t i = 0; i < count; ++i ) {
			rig.owner[i] = above( skin.joints[i], true );
			rig.parent[i] = above( skin.joints[i], false );
			rig.origin[i] = uf::matrix::multiply( uf::matrix::inverse( skin.inverseBindMatrices[i] ), pod::Vector3f{ 0, 0, 0 } );
		}
		return rig;
	}

	uf::stl::vector<LimbShape> limbShapes( const pod::Graph& graph, const pod::Node& node, const Rig& rig ) {
		auto& storage = uf::graph::getStorage( graph );
		auto& skin = storage.skins[graph.skins[node.skin]];
		auto& mesh = storage.meshes[graph.meshes[node.mesh]];

		// the vertices of each body, in the space of its joint (the joint that moves a vertex the most, as the skin would say, and the body that joint goes with)
		uf::stl::vector<uf::stl::vector<pod::Vector3f>> vertices( skin.joints.size() );
		for ( const auto& view : mesh.buffer_views ) {
			auto posView = view["position"];
			auto jointsView = view["joints"];
			auto weightView = view["weights"];
			for ( auto i = 0; i < view.vertex.count; ++i ) {
				auto pos = uf::mesh::fetchVertex( view, posView, i );
				auto joints = uf::mesh::fetchVertexAttribute<pod::Vector4us>( view, jointsView, i );
				auto weights = uf::mesh::fetchVertexAttribute<pod::Vector4f>( view, weightView, i );
				int best = -1; float most = 0.0f;
				for ( auto w = 0; w < 4; ++w ) if ( weights[w] > most ) { most = weights[w]; best = w; }
				if ( best == -1 || joints[best] >= skin.joints.size() ) continue;
				int32_t owner = rig.owner[joints[best]];
				if ( owner < 0 ) continue;
				vertices[owner].emplace_back( uf::matrix::multiply( skin.inverseBindMatrices[owner], pos ) );
			}
		}

		uf::stl::vector<LimbShape> shapes( skin.joints.size() );
		for ( size_t i = 0; i < skin.joints.size(); ++i ) {
			if ( !rig.hasBody[i] ) continue;
			auto& shape = shapes[i];
			auto& points = vertices[i];
			shape.skinned = points.size() >= 4;

			// towards the joints of the bodies that hang from this one (the limb runs from its joint outwards), in the space of this joint
			pod::Vector3f towards = {};
			size_t children = 0;
			for ( size_t c = 0; c < skin.joints.size(); ++c ) {
				if ( !rig.hasBody[c] || rig.parent[c] != (int32_t) i ) continue;
				towards += uf::matrix::multiply( skin.inverseBindMatrices[i], rig.origin[c] );
				++children;
			}
			if ( children > 0 ) towards = towards / (float) children;

			if ( !shape.skinned ) {
				// nothing follows this joint: a short stub towards its child joints, that collides with nothing
				shape.end = towards;
				shape.radius = std::max( uf::vector::norm( shape.end ) * 0.15f, 0.01f );
				continue;
			}

			// the limb is the vertices the joint moves: a capsule along the way they stretch the most, as long as they reach and as wide as most of them are
			pod::Vector3f mean = {};
			for ( auto& p : points ) mean += p;
			mean = mean / (float) points.size();
			float c[3][3] = {};
			for ( auto& p : points ) {
				auto d = p - mean;
				for ( int r = 0; r < 3; ++r ) for ( int k = 0; k < 3; ++k ) c[r][k] += d[r] * d[k];
			}
			pod::Vector3f axis = { 1, 0, 0 };
			// the first of the principal axes of those, by power iteration (a few rounds are plenty: it is the direction that matters, and a round one has none worth the name)
			pod::Vector3f guess = { 0.577f, 0.577f, 0.577f };
			for ( int round = 0; round < 24; ++round ) {
				pod::Vector3f next = { c[0][0] * guess.x + c[0][1] * guess.y + c[0][2] * guess.z, c[1][0] * guess.x + c[1][1] * guess.y + c[1][2] * guess.z, c[2][0] * guess.x + c[2][1] * guess.y + c[2][2] * guess.z };
				float n = uf::vector::norm( next );
				if ( n < 1.0e-12f ) break;
				guess = next / n;
			}
			axis = guess;
			// which way along it: towards the child joints when there are some
			if ( uf::vector::dot( towards, axis ) < 0.0f || ( uf::vector::norm( towards ) < 1.0e-5f && uf::vector::dot( mean, axis ) < 0.0f ) ) axis = axis * -1.0f;

			float lo = FLT_MAX, hi = -FLT_MAX;
			uf::stl::vector<float> distances;
			distances.reserve( points.size() );
			for ( auto& p : points ) {
				auto d = p - mean;
				float t = uf::vector::dot( d, axis );
				lo = std::min( lo, t ); hi = std::max( hi, t );
				distances.emplace_back( uf::vector::norm( d - axis * t ) );
			}
			std::sort( distances.begin(), distances.end() );
			shape.radius = std::max( distances[(size_t) ( (float) ( distances.size() - 1 ) * 0.85f )], 0.01f );
			float mid = ( lo + hi ) * 0.5f, half = std::max( ( hi - lo ) * 0.5f - shape.radius, 0.0f );
			shape.start = mean + axis * ( mid - half );
			shape.end = mean + axis * ( mid + half );
		}
		return shapes;
	}
}

void uf::graph::rigRagdoll( pod::Graph& graph, pod::Node& node ) {
	auto& storage = uf::graph::getStorage( graph );
	auto& name = graph.skins[node.skin];
	auto& skin = storage.skins[name];

	ext::json::Value described = graph.metadata["ragdoll"]; // (a copy: what the model says about its ragdoll, when it does)
	auto rig = ::makeRig( graph, skin, described );
	auto shapes = ::limbShapes( graph, node, rig );

	// what the model says about each body and each joint, by the name of the joint they are on (the child's, for a joint between two)
	struct Said { float mass = 0.0f, damping = -1.0f, rotdamping = -1.0f; uf::stl::string surfaceprop; ext::json::Value hull; };
	uf::stl::unordered_map<uf::stl::string, Said> said;
	uf::stl::unordered_map<uf::stl::string, pod::Vector<float, 6>> limits;
	if ( ext::json::isArray( described["bodies"] ) ) ext::json::forEach( described["bodies"], [&]( ext::json::Value& body ){
		auto& s = said[body["name"].as<uf::stl::string>("")];
		s.mass = body["mass"].as<float>( 0.0f );
		s.damping = body["damping"].as<float>( -1.0f );
		s.rotdamping = body["rotdamping"].as<float>( -1.0f );
		s.surfaceprop = body["surfaceprop"].as<uf::stl::string>( "" );
		s.hull = body["hull"];
	});
	// (a model that has hulls can have a limb's collider be the solid the file gives it, with `hulls`. They are off unless asked for: a hull's contact with a mesh is one point at a time, and a ragdoll made of them
	// rocks for seconds on a ramp, a platform or crates where the capsules lie still within three. A limb without one, or with them off, has a capsule fitted to its skin)
	const bool hulls = described["hulls"].as<bool>( true ); // (the solids the model describes; `hulls: false` has capsules on the limbs instead)
	if ( ext::json::isArray( described["constraints"] ) ) ext::json::forEach( described["constraints"], [&]( ext::json::Value& constraint ){
		auto& l = limits[constraint["child"].as<uf::stl::string>("")];
		for ( auto k = 0; k < 6; ++k ) l[k] = constraint["limits"][k].as<float>( 0.0f );
	});

	UF_MSG_DEBUG_IN( Asset, "Ragdoll: {} joints, {} with a body ({} bodies and {} limits described)", skin.joints.size(), std::count( rig.hasBody.begin(), rig.hasBody.end(), true ), said.size(), limits.size() );

	// the pose it starts in can be a frame of one of the graph's animations (graph.metadata["ragdoll"]["animation"], a sequence of a Source model, at ["time"] seconds into it): the joints are put where
	// it has them, as the animation would, and what ["pose"] says comes after as a change to that. The bodies take their places from the joints
	if ( described["animation"].is<uf::stl::string>() ) {
		uf::stl::string key = graph.metadata["key"].as<uf::stl::string>( "" );
		if ( key != "" ) key += ":";
		auto found = storage.animations.map.find( key + described["animation"].as<uf::stl::string>() );
		if ( found == storage.animations.map.end() ) {
			UF_MSG_WARNING( "The ragdoll's start animation is not one of the graph's: {}", described["animation"].as<uf::stl::string>() );
		} else {
			const float time = described["time"].as<float>( 0.0f );
			size_t placed = 0;
			for ( auto& channel : found->second.channels ) {
				auto& sampler = found->second.samplers[channel.sampler];
				if ( sampler.inputs.empty() || sampler.inputs.size() != sampler.outputs.size() || channel.node < 0 || channel.node >= (int32_t) graph.nodes.size() ) continue;
				auto& jointNode = graph.nodes[channel.node];
				if ( !jointNode.entity ) continue;
				// (the frames either side of the time: the first or the last when it is outside them)
				size_t i = 0;
				while ( i + 1 < sampler.inputs.size() && sampler.inputs[i + 1] < time ) ++i;
				const size_t j = std::min( i + 1, sampler.inputs.size() - 1 );
				const float span = sampler.inputs[j] - sampler.inputs[i];
				const float a = span > 1.0e-6f ? std::clamp( ( time - sampler.inputs[i] ) / span, 0.0f, 1.0f ) : 0.0f;
				auto& transform = jointNode.entity->getComponent<pod::Transform<>>();
				if ( channel.path == "translation" ) transform.position = uf::vector::mix( sampler.outputs[i], sampler.outputs[j], a );
				else if ( channel.path == "rotation" ) transform.orientation = uf::quaternion::normalize( uf::quaternion::slerp( sampler.outputs[i], sampler.outputs[j], a ) );
				else continue;
				++placed;
			}
			UF_MSG_DEBUG_IN( Asset, "Ragdoll starts in {} at {} s: {} of its tracks applied", found->first, time, placed );
		}
	}

	// the pose it starts in, if it is given (graph.metadata["ragdoll"]["pose"]: a joint's name and its three angles in degrees about its own axes, as Source's limits are, from the pose the skin is made in):
	// the joints are turned before the bodies are made, which take their places from them. The engine's axes are Source's through (x, y, z) -> (-y, z, x), and a right handed turn about one is a turn the other way about the other
	if ( ext::json::isObject( described["pose"] ) ) ext::json::forEach( described["pose"], [&]( const uf::stl::string& jointName, ext::json::Value& angles ) {
		for ( auto i = 0; i < skin.joints.size(); ++i ) {
			auto& jointNode = graph.nodes[skin.joints[i]];
			if ( jointNode.name != jointName || !jointNode.entity ) continue;
			const float rad = (float) M_PI / 180.0f;
			pod::Vector3f turn = { angles[1].as<float>( 0.0f ) * rad, -angles[2].as<float>( 0.0f ) * rad, -angles[0].as<float>( 0.0f ) * rad };
			float angle = uf::vector::norm( turn );
			if ( angle < 1.0e-6f ) break;
			auto& transform = jointNode.entity->getComponent<pod::Transform<>>();
			transform.orientation = uf::quaternion::normalize( uf::quaternion::multiply( transform.orientation, uf::quaternion::axisAngle( turn / angle, angle ) ) );
			break;
		}
	});

	// create physics bodies: one per joint that has one, a capsule that is the limb the joint moves (the skeleton's first bone has one too: a glTF's joints hang from an armature node that is not one of them, but a Source model's pelvis is the root)
	uf::stl::vector<pod::PhysicsBody*> bodies( skin.joints.size(), NULL );
	const float density = 1000.0f; // a person is about as dense as water
	for ( auto i = 0; i < skin.joints.size(); ++i ) {
		auto nodeID = skin.joints[i];
		auto& jointNode = graph.nodes[nodeID];
		if ( !rig.hasBody[i] || !jointNode.entity ) continue;
		auto& entity = *jointNode.entity;
		auto& shape = shapes[i];
		auto& says = said[jointNode.name];

		float length = uf::vector::distance( shape.start, shape.end );
		float radius = shape.radius;
		auto dir = length > 1.0e-5f ? ( shape.end - shape.start ) / length : pod::Vector3f{ 0, 1, 0 };
		float half = length * 0.5f; // (the shape is the segment the capsule's cylinder covers: a limb no longer than it is thick has none, and is a ball)
		auto offset = ( shape.start + shape.end ) * 0.5f;

		// the limb weighs what the model says, or what its volume does at that density: a cylinder and the two half spheres of its caps. A mass of 0 is a body that never moves
		float mass = says.mass;
		if ( mass <= 0.0f ) mass = density * ( (float) M_PI * radius * radius * half * 2.0f + (4.0f / 3.0f) * (float) M_PI * radius * radius * radius );
		mass = std::max( mass, 0.1f );

		// the file's own shape for it, when there is one: its points are about the solid's centre of mass, which is where the body is
		uf::Mesh* hull = NULL;
		pod::Vector3f hullCenter = {};
		if ( hulls && shape.skinned && ext::json::isObject( says.hull ) && ext::json::isArray( says.hull["points"] ) ) {
			hullCenter = uf::vector::decode( says.hull["center"], pod::Vector3f{} );
			hull = ::hullMesh( graph.name + "|" + graph.metadata["key"].as<uf::stl::string>( "" ) + "|" + jointNode.name, says.hull, hullCenter );
			if ( hull ) offset = hullCenter;
		}

		auto& body = uf::physics::create( entity, mass, offset, uf::quaternion::identity() );
		bodies[i] = &body;
		// a limb does not bounce, rolls to a stop on a floor, and grips it; the damping takes the last of the energy out of a joint (a body that moves for ever never goes to sleep)
		body.linearDamping = says.damping >= 0.0f ? says.damping : 0.05f;
		body.angularDamping = says.rotdamping >= 0.0f ? says.rotdamping : 0.15f;
		body.material.restitution = says.surfaceprop.empty() ? 0.0f : ::restitutionOf( says.surfaceprop ); // (a model that does not say what its limbs are made of, a glTF, does not bounce)
		body.material.staticFriction = 0.8f;
		body.material.dynamicFriction = 0.6f;
		body.material.rollingFriction = 0.02f;
		body.material.spinningFriction = 0.01f;
		// a joint no vertex follows (a bone that is only there for the others) has nothing to collide with
		if ( !shape.skinned ) uf::physics::setColliderCategory( body, pod::Collider::CATEGORY_NONE );
		else {
			// the limbs collide with the world and with other ragdolls; with each other only where the group made below says (the ones next to each other are joined, and it is the others, an arm against the chest, that the joints end up fighting)
			uf::physics::setColliderCategory( body, pod::Collider::CATEGORY_RAGDOLL );
			uf::physics::setColliderMask( body, pod::Collider::MASK_RAGDOLL );
		}
		if ( hull ) uf::physics::initialize( body, *hull, true );
		else if ( half < 0.005f ) uf::physics::initialize( body, pod::Sphere{ radius } ); // (a capsule with no length has no axis to work with)
		else uf::physics::initialize( body, pod::Capsule{ radius, dir * half } );
	}

	// create constraints: a joint holds a limb to the one it hangs from at the joint's own origin, with its limits
	const float swingLimit = (float) M_PI * 2.0f / 3.0f, twistLimit = (float) M_PI / 4.0f;
	for ( auto i = 0; i < skin.joints.size(); ++i ) {
		if ( !bodies[i] || rig.parent[i] < 0 || !bodies[rig.parent[i]] ) continue; // no body, or none to hang from

		auto& bodyA = *bodies[rig.parent[i]];
		auto& bodyB = *bodies[i];
		auto tA = uf::transform::flatten( *bodyA.transform );
		auto tB = uf::transform::flatten( *bodyB.transform );

		auto pivot = tB.position; // the joint
		auto along = tB.position - tA.position;
		auto axis = uf::vector::norm( along ) > 1.0e-5f ? uf::vector::normalize( along ) : pod::Vector3f{ 0, 1, 0 };

		auto& constraint = uf::physics::constrain( bodyA, bodyB );
		auto found = limits.find( graph.nodes[skin.joints[i]].name );
		if ( found == limits.end() ) {
			uf::physics::constrainConeTwist( constraint, pivot, axis, swingLimit, twistLimit );
			continue;
		}
		// the model's limits are degrees about the axes of the joint's bone, in Source's axes: the engine's are the same axes by (x, y, z) -> (-y, z, x), which turns the other way about each
		auto& l = found->second;
		const float rad = (float) M_PI / 180.0f;
		pod::Vector3f lower = { l[2] * rad, -l[5] * rad, -l[1] * rad };
		pod::Vector3f upper = { l[3] * rad, -l[4] * rad, -l[0] * rad };
		// the limits are about the pose the skin is made in, whatever pose the bodies were put in: where B is from A there
		auto bind = [&]( int32_t joint ) { return uf::quaternion::fromMatrix( uf::matrix::inverse( skin.inverseBindMatrices[joint] ) ); };
		auto rest = uf::quaternion::multiply( uf::quaternion::inverse( bind( rig.parent[i] ) ), bind( i ) );
		uf::physics::constrainRagdoll( constraint, pivot, lower, upper, &rest );
	}

	// what collides with what among the limbs. A model that says which pairs of its bodies do (Source's: the forearms against the body, the legs against each other) has those and no others, one that says all of
	// them do (Source's, a model with no rules) has all of them, and none of them the ones that are joined to each other, which cannot help touching. One that says nothing has none: its limbs only collide with
	// the rest of the world. (A group is 64 bodies at most.)
	{
		static uint32_t groups = 0;
		uf::stl::vector<int32_t> index( skin.joints.size(), -1 );
		int32_t count = 0;
		for ( size_t i = 0; i < skin.joints.size(); ++i ) if ( bodies[i] ) index[i] = count++;
		const bool grouped = count <= 64;
		// (VPhysics' rule, which a model from a file brings: with no rules every limb collides with every other but the ones it is joined to, with rules only the pairs they name. A model that says
		// nothing, one of a glTF, has none: limbs fitted to its skin overlap where it bends)
		const uf::stl::string collideMode = described["selfCollide"].as<uf::stl::string>( ext::json::isArray( described["collide"] ) && described["collide"].size() > 0 ? "pairs" : "none" );
		uf::stl::vector<uint64_t> ignores( skin.joints.size(), collideMode == "all" ? 0ull : ~0ull );
		if ( collideMode == "pairs" && ext::json::isArray( described["collide"] ) ) ext::json::forEach( described["collide"], [&]( ext::json::Value& pair ){
			int32_t a = -1, b = -1;
			for ( size_t i = 0; i < skin.joints.size(); ++i ) {
				auto& jointName = graph.nodes[skin.joints[i]].name;
				if ( jointName == pair[0].as<uf::stl::string>( "" ) ) a = (int32_t) i;
				if ( jointName == pair[1].as<uf::stl::string>( "" ) ) b = (int32_t) i;
			}
			if ( a < 0 || b < 0 || index[a] < 0 || index[b] < 0 ) return;
			ignores[a] &= ~( 1ull << index[b] );
			ignores[b] &= ~( 1ull << index[a] );
		});
		++groups;
		for ( size_t i = 0; i < skin.joints.size(); ++i ) {
			if ( !bodies[i] ) continue;
			if ( rig.parent[i] >= 0 && bodies[rig.parent[i]] ) { // (the ones that are joined)
				ignores[i] |= 1ull << index[rig.parent[i]];
				ignores[rig.parent[i]] |= 1ull << index[i];
			}
		}
		for ( size_t i = 0; i < skin.joints.size(); ++i ) {
			if ( !bodies[i] ) continue;
			if ( grouped ) uf::physics::setColliderGroup( *bodies[i], groups, (uint32_t) index[i], ignores[i] );
			else uf::physics::setColliderMask( *bodies[i], pod::Collider::MASK_DYNAMIC & ~pod::Collider::CATEGORY_RAGDOLL );
		}
	}

	graph.flags.ragdolled = true;
	// works only pre-init and for no scaling
}
