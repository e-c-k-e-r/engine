#include <uf/engine/graph/graph.h>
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
	{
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

		for ( auto& channel : animation->channels ) {
			auto& sampler = animation->samplers[channel.sampler];
			if ( sampler.interpolator != "LINEAR" ) continue;
			for ( size_t i = 0; i + 1 < sampler.inputs.size() && i + 1 < sampler.outputs.size(); ++i ) { // was `size() - 1`: an empty sampler wraps the bound to SIZE_MAX and the walk runs off the buffer
				if ( !(animation->cur >= sampler.inputs[i] && animation->cur <= sampler.inputs[i+1]) ) continue;
				float a = (animation->cur - sampler.inputs[i]) / (sampler.inputs[i+1] - sampler.inputs[i]);
				auto& transform = graph.nodes[channel.node].transform;
				if ( channel.path == "translation" ) {
					transform.position = uf::vector::mix( sampler.outputs[i], sampler.outputs[i+1], a );
				} else if ( channel.path == "rotation" ) {
					transform.orientation = uf::quaternion::normalize( uf::quaternion::slerp(sampler.outputs[i], sampler.outputs[i+1], a) );
				} else if ( channel.path == "scale" ) {
					transform.scale = uf::vector::mix( sampler.outputs[i], sampler.outputs[i+1], a );
				}
			}
		}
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
	for ( auto& node : graph.nodes ) uf::graph::updateAnimation( graph, node );
}
void uf::graph::updateAnimation( pod::Graph& graph, pod::Node& node ) {
	auto& storage = uf::graph::getStorage( graph );

	if ( 0 <= node.skin && node.skin < graph.skins.size() ) {
		pod::Matrix4f nodeMatrix = ::worldMatrix( graph, node.index );
		pod::Matrix4f inverseTransform = uf::matrix::inverse( nodeMatrix );

		pod::Matrix4f invArmatureMatrix = uf::matrix::identity();
		if ( graph.root.entity && graph.root.entity->hasComponent<pod::Transform<>>() ) {
			auto armTf = uf::transform::flatten( graph.root.entity->getComponent<pod::Transform<>>() );
			invArmatureMatrix = uf::matrix::inverse( uf::transform::model( armTf ) );
		}

		auto& skinName = graph.skins[node.skin];
		auto& skin = storage.skins[skinName];
		auto objectKeyName = ::keyedID(node.object);
		auto& joints = storage.joints[objectKeyName];
		joints.resize( skin.joints.size() );
		for ( size_t i = 0; i < skin.joints.size(); ++i ) {
			auto nodeID = skin.joints[i];
			auto& node = graph.nodes[nodeID];

			pod::Matrix4f matrix = uf::matrix::identity();
			bool ragdolled = node.entity && node.entity->hasComponent<pod::PhysicsBody>();
			if ( ragdolled ) {
				auto transform = uf::transform::flatten( node.entity->getComponent<pod::Transform<>>() );
				matrix = invArmatureMatrix * uf::transform::model( transform );
			} else if ( graph.settings.animations.override.a >= 0 || !graph.sequence.empty() ) {
				matrix = ::worldMatrix(graph, nodeID);
			} else {
				joints[i] = matrix;
				continue;
			}
			
			joints[i] = inverseTransform * matrix * skin.inverseBindMatrices[i];
		}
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
	uf::stl::vector<LimbShape> limbShapes( const pod::Graph& graph, const pod::Node& node ) {
		auto& storage = uf::graph::getStorage( graph );
		auto& skin = storage.skins[graph.skins[node.skin]];
		auto& mesh = storage.meshes[graph.meshes[node.mesh]];

		// the vertices of each joint, in the space of that joint (the one that moves a vertex the most, as the skin would say)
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
				vertices[joints[best]].emplace_back( uf::matrix::multiply( skin.inverseBindMatrices[joints[best]], pos ) );
			}
		}

		uf::stl::vector<bool> isJoint( graph.nodes.size(), false );
		for ( auto nodeID : skin.joints ) isJoint[nodeID] = true;

		uf::stl::vector<LimbShape> shapes( skin.joints.size() );
		for ( size_t i = 0; i < skin.joints.size(); ++i ) {
			auto& joint = graph.nodes[skin.joints[i]];
			auto& shape = shapes[i];
			auto& points = vertices[i];
			shape.skinned = points.size() >= 4;

			if ( !shape.skinned ) {
				// nothing follows this joint: a short stub towards its child joints, that collides with nothing
				pod::Vector3f end = {};
				size_t children = 0;
				for ( auto child : joint.children ) {
					if ( !isJoint[child] ) continue;
					end += graph.nodes[child].transform.position;
					++children;
				}
				if ( children > 0 ) shape.end = end / (float) children;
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
			// which way along it: towards the child joints when there are some (the limb runs from its joint outwards)
			pod::Vector3f towards = {};
			for ( auto child : joint.children ) if ( isJoint[child] ) towards += graph.nodes[child].transform.position;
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

	auto shapes = ::limbShapes( graph, node );

	// create physics bodies: one per joint that has a parent, a capsule that is the limb the joint moves
	uf::stl::vector<pod::PhysicsBody*> bodies( graph.nodes.size(), NULL );
	const float density = 1000.0f; // a person is about as dense as water
	for ( auto i = 0; i < skin.joints.size(); ++i ) {
		auto nodeID = skin.joints[i];
		auto& jointNode = graph.nodes[nodeID];
		if ( jointNode.parent < 0 ) continue; // root node, skip
		auto& entity = *jointNode.entity;
		auto& shape = shapes[i];

		float length = uf::vector::distance( shape.start, shape.end );
		float radius = shape.radius;
		auto dir = length > 1.0e-5f ? ( shape.end - shape.start ) / length : pod::Vector3f{ 0, 1, 0 };
		float half = length * 0.5f; // (the shape is the segment the capsule's cylinder covers: a limb no longer than it is thick has none, and is a ball)
		auto offset = ( shape.start + shape.end ) * 0.5f;

		// the limb weighs what its volume does at that density: a cylinder and the two half spheres of its caps. A mass of 0 is a body that never moves
		float mass = density * ( (float) M_PI * radius * radius * half * 2.0f + (4.0f / 3.0f) * (float) M_PI * radius * radius * radius );
		mass = std::max( mass, 0.1f );

		auto& body = uf::physics::create( entity, mass, offset, uf::quaternion::identity() );
		bodies[nodeID] = &body;
		// a limb does not bounce, rolls to a stop on a floor, and grips it; the damping takes the last of the energy out of a joint (a body that moves for ever never goes to sleep)
		body.linearDamping = 0.05f;
		body.angularDamping = 0.15f;
		body.material.restitution = 0.0f;
		body.material.staticFriction = 0.8f;
		body.material.dynamicFriction = 0.6f;
		body.material.rollingFriction = 0.02f;
		body.material.spinningFriction = 0.01f;
		// a joint no vertex follows (a bone that is only there for the others) has nothing to collide with
		if ( !shape.skinned ) uf::physics::setColliderCategory( body, pod::Collider::CATEGORY_NONE );
		else {
			// the limbs collide with the world and not with each other (the ones next to each other are joined, and it is the others, an arm against the chest, that the joints end up fighting)
			uf::physics::setColliderCategory( body, pod::Collider::CATEGORY_RAGDOLL );
			uf::physics::setColliderMask( body, pod::Collider::MASK_RAGDOLL );
		}
		if ( half < 0.005f ) uf::physics::initialize( body, pod::Sphere{ radius } ); // (a capsule with no length has no axis to work with)
		else uf::physics::initialize( body, pod::Capsule{ radius, dir * half } );
	}

	// create constraints: a joint holds a limb to the one before it at the joint's own origin, with its limits
	const float swingLimit = (float) M_PI * 2.0f / 3.0f, twistLimit = (float) M_PI / 4.0f;
	for ( auto i = 0; i < skin.joints.size(); ++i ) {
		auto nodeID = skin.joints[i];
		auto& jointNode = graph.nodes[nodeID];
		if ( jointNode.parent < 0 || !bodies[jointNode.parent] ) continue; // no parent body, skip constraint
		if ( !bodies[nodeID] ) continue; // no node body, skip constraint

		auto& bodyA = *bodies[jointNode.parent];
		auto& bodyB = *bodies[nodeID];
		auto tA = uf::transform::flatten( *bodyA.transform );
		auto tB = uf::transform::flatten( *bodyB.transform );

		auto pivot = tB.position; // the joint
		auto along = tB.position - tA.position;
		auto axis = uf::vector::norm( along ) > 1.0e-5f ? uf::vector::normalize( along ) : pod::Vector3f{ 0, 1, 0 };

		auto& constraint = uf::physics::constrain( bodyA, bodyB );
		uf::physics::constrainConeTwist( constraint, pivot, axis, swingLimit, twistLimit );
	}

	// works only pre-init and for no scaling
}