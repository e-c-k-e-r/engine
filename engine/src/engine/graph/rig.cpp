#include <uf/engine/graph/graph.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/math/physics/narrowphase/ray.h>

// The stage that runs after the animation (graph.rig). A model's importer says what it has in the graph's metadata, by the names of its nodes:
//
//   metadata["ik"]: [ { "name": "left_leg", "joints": ["thigh", "calf", "foot"],   // root first; each the child of the one before
//                       "pole": [x, y, z],                                           // the way the middle bends, in the root joint's own axes (a Source `kneeDir`)
//                       "limits": { "calf": { "min": [x, y, z], "max": [x, y, z], "rest": [x, y, z, w] } } } ]   // radians, the components of the rotation vector from the rest (the node's rotation when it is not given)
//   metadata["springs"]: [ { "bone": "tassel", "flags": 1, "axes": { "left": [...], "up": [...], "forward": [...] },   // the bone's own axes
//                            "length": 0.1, "gravity": 0.0, "yaw": [stiffness, damping], "pitch": [...], "along": [...], "angle": 0.5,
//                            "yawLimit": [min, max], "pitchLimit": [min, max],
//                            "base": { "gravity": 0, "stiffness": 0, "damping": 0, "min": [..], "max": [..], "friction": [..] },   // (pod::SpringBone)
//                            "colliders": ["head"] } ]   // what the tip is kept out of
//   metadata["rig"]["ground"]: feet on uneven ground (see pod::Rig::Ground); `ik[].sole` is how high the chain's end joint is above the sole of its foot
//   metadata["colliders"]: [ { "name": "head", "node": "Head" (or its index), "shape": "sphere" | "capsule", "offset": [x, y, z], "tail": [x, y, z], "radius": 0.1, "inside": false } ]   // in the node's own space
//   metadata["springChains"]: [ { "name": "hair", "bones": ["Hair1", { "node": "Hair2", "stiffness": 0.5 }, ...],   // VRM's: parents before children (names or indices), each turned to point at its tail
//                                 "stiffness": 1.0, "drag": 0.4, "gravity": 0.0, "gravityDir": [0, -1, 0], "radius": 0.02, "colliders": ["head"] } ]
//
// A chain does nothing until it has a target (uf::graph::ikTarget); a spring bone is always running. Both turn nodes (the base of a spring bone can move its node too), from where the animation has them, and
// the joints' matrices are made from what they leave.
namespace {
	using Vec = pod::Vector3f;
	using Quat = pod::Quaternion<>;

	inline Quat mul( const Quat& a, const Quat& b ) { return uf::quaternion::multiply( a, b ); }
	inline Quat conj( const Quat& q ) { return { -q.x, -q.y, -q.z, q.w }; }
	inline Vec rotated( const Quat& q, const Vec& v ) { return uf::quaternion::rotate( q, v ); }
	inline Vec scaled( const Vec& v, float s ) { return { v.x * s, v.y * s, v.z * s }; }
	inline Vec plus( const Vec& a, const Vec& b ) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
	inline Vec minus( const Vec& a, const Vec& b ) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
	inline float dot( const Vec& a, const Vec& b ) { return a.x * b.x + a.y * b.y + a.z * b.z; }
	inline float length( const Vec& v ) { return std::sqrt( dot( v, v ) ); }
	inline bool same( const Quat& a, const Quat& b ) { return a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w; }
	inline bool same( const Vec& a, const Vec& b ) { return a.x == b.x && a.y == b.y && a.z == b.z; }
	Quat normalized( const Quat& q ) {
		const float n = std::sqrt( q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w );
		return n < 1.0e-12f ? Quat{ 0, 0, 0, 1 } : Quat{ q.x / n, q.y / n, q.z / n, q.w / n };
	}

	inline bool validNode( const pod::Graph& graph, int32_t index ) { return 0 <= index && (size_t) index < graph.nodes.size(); }

	// a node's place in the world: where it is, how it is turned, and how big (one number: a skeleton is scaled alike on its axes)
	struct Frame {
		Vec p = {};
		Quat q = { 0, 0, 0, 1 };
		float s = 1.0f;
	};
	Frame armature( pod::Graph& graph ) { // the entity the graph is on, which puts its model in the world
		Frame f;
		if ( graph.root.entity && graph.root.entity->hasComponent<pod::Transform<>>() ) {
			auto t = uf::transform::flatten( graph.root.entity->getComponent<pod::Transform<>>() );
			f.p = t.position;
			f.q = normalized( t.orientation );
			f.s = std::fabs( t.scale.x ) > 1.0e-6f ? t.scale.x : 1.0f;
		}
		return f;
	}
	Frame compose( const Frame& parent, const pod::Transform<>& local ) {
		Frame f;
		f.p = plus( parent.p, rotated( parent.q, scaled( local.position, parent.s ) ) );
		f.q = normalized( mul( parent.q, local.orientation ) );
		f.s = parent.s * ( std::fabs( local.scale.x ) > 1.0e-6f ? local.scale.x : 1.0f );
		return f;
	}
	// (the node's own parents, found by `parent`, as the joints are; -1 is the armature itself)
	Frame frameOf( pod::Graph& graph, int32_t index ) {
		int32_t path[96];
		size_t depth = 0;
		for ( int32_t i = index; ::validNode( graph, i ) && depth < 96; i = graph.nodes[i].parent ) path[depth++] = i;
		Frame f = armature( graph );
		while ( depth > 0 ) f = compose( f, graph.nodes[path[--depth]].transform );
		return f;
	}

	Vec vec( ext::json::Value& v, const Vec& fallback = {} ) {
		if ( !ext::json::isArray( v ) || v.size() < 3 ) return fallback;
		return { v[0].as<float>( fallback.x ), v[1].as<float>( fallback.y ), v[2].as<float>( fallback.z ) };
	}
	void pair( ext::json::Value& v, float& a, float& b ) {
		if ( !ext::json::isArray( v ) || v.size() < 2 ) return;
		a = v[0].as<float>( a ); b = v[1].as<float>( b );
	}

	// a node by its name or by its index
	int32_t nodeRef( pod::Graph& graph, ext::json::Value& v, const uf::stl::unordered_map<uf::stl::string, int32_t>& names ) {
		if ( v.is_number() ) { const int32_t i = v.as<int32_t>( -1 ); return ::validNode( graph, i ) ? i : -1; }
		auto it = names.find( v.as<uf::stl::string>( "" ) );
		return it == names.end() ? -1 : it->second;
	}

	// The chains and spring bones of the metadata, as the nodes they are, when the metadata is not what they were made from (the targets that chains had are kept)
	bool resolve( pod::Graph& graph ) {
		auto& rig = graph.rig;
		if ( rig.revision == graph.metadataRevision ) return false;
		rig.revision = graph.metadataRevision;
		auto old = std::move( rig.chains );
		rig.chains.clear();
		rig.springs.clear();

		// (what the old ones had done to their nodes is undone: the new ones start from the animation's pose, and know nothing of what was left in them)
		bool restored = false;
		for ( auto& d : rig.driven ) {
			if ( !d.valid ) continue;
			auto& transform = graph.nodes[d.node].transform;
			if ( ::same( transform.orientation, d.written ) ) transform.orientation = d.base;
			if ( ::same( transform.position, d.writtenPosition ) ) transform.position = d.basePosition;
			restored = true;
		}
		rig.driven.clear();

		const bool hasChains = graph.metadata.contains( "ik" ) && ext::json::isArray( graph.metadata["ik"] );
		const bool hasSprings = graph.metadata.contains( "springs" ) && ext::json::isArray( graph.metadata["springs"] );
		const bool hasGroups = graph.metadata.contains( "springChains" ) && ext::json::isArray( graph.metadata["springChains"] );
		rig.colliders.clear();
		rig.groups.clear();
		rig.rules.clear();
		const pod::World* world = rig.ground.world;
		float drop = rig.ground.drop;
		rig.ground = pod::Rig::Ground{};
		rig.ground.world = world;
		rig.ground.drop = drop;
		if ( !hasChains && !hasSprings && !hasGroups ) return restored;

		uf::stl::unordered_map<uf::stl::string, int32_t> nodes;
		for ( int32_t i = (int32_t) graph.nodes.size() - 1; i >= 0; --i ) nodes[graph.nodes[i].name] = i; // (the first of a name)
		uf::stl::unordered_map<int32_t, size_t> driven;
		auto drive = [&]( int32_t node ) {
			auto it = driven.find( node );
			if ( it != driven.end() ) return it->second;
			auto& d = rig.driven.emplace_back();
			d.node = node;
			return driven[node] = rig.driven.size() - 1;
		};

		// what the spring bones are kept out of, and a list of them by name
		if ( graph.metadata.contains( "colliders" ) && ext::json::isArray( graph.metadata["colliders"] ) ) ext::json::forEach( graph.metadata["colliders"], [&]( ext::json::Value& entry ) {
			pod::Rig::Collider collider;
			collider.name = entry["name"].as<uf::stl::string>( "" );
			collider.node = ::nodeRef( graph, entry["node"], nodes );
			if ( collider.node < 0 ) { UF_MSG_WARNING( "Collider '{}' is on a node that the graph does not have: not used", collider.name ); return; }
			collider.local.capsule = entry["shape"].as<uf::stl::string>( "sphere" ) == "capsule";
			collider.local.inside = entry["inside"].as<bool>( false );
			collider.local.head = vec( entry["offset"] );
			collider.local.tail = collider.local.capsule ? vec( entry["tail"] ) : collider.local.head;
			collider.local.radius = entry["radius"].as<float>( 0.0f );
			collider.world = collider.local;
			rig.colliders.emplace_back( std::move( collider ) );
		});
		auto collidersOf = [&]( ext::json::Value& list ) {
			uf::stl::vector<size_t> found;
			if ( ext::json::isArray( list ) ) ext::json::forEach( list, [&]( ext::json::Value& name ){
				for ( size_t i = 0; i < rig.colliders.size(); ++i ) if ( rig.colliders[i].name == name.as<uf::stl::string>( "" ) ) found.emplace_back( i );
			});
			return found;
		};

		if ( hasChains ) ext::json::forEach( graph.metadata["ik"], [&]( ext::json::Value& entry ) {
			pod::Rig::Chain chain;
			chain.name = entry["name"].as<uf::stl::string>( "" );
			bool ok = ext::json::isArray( entry["joints"] ) && entry["joints"].size() >= 2;
			if ( ok ) ext::json::forEach( entry["joints"], [&]( ext::json::Value& name ){
				auto it = nodes.find( name.as<uf::stl::string>( "" ) );
				if ( it == nodes.end() ) { ok = false; return; }
				if ( !chain.joints.empty() && graph.nodes[it->second].parent != chain.joints.back() ) { ok = false; return; } // (each is the child of the one before)
				chain.joints.emplace_back( it->second );
			});
			if ( !ok ) {
				UF_MSG_WARNING( "IK chain '{}' does not name joints that are each the child of the one before: not used", chain.name );
				return;
			}
			chain.pole = vec( entry["pole"] );
			chain.sole = entry["sole"].as<float>( 0.0f );
			chain.limits.resize( chain.joints.size() );
			for ( size_t i = 0; i < chain.joints.size(); ++i ) {
				auto& node = graph.nodes[chain.joints[i]];
				auto& limit = chain.limits[i];
				limit.rest = node.transform.orientation;
				auto& said = entry["limits"][node.name];
				if ( ext::json::isObject( said ) ) {
					limit.limited = true;
					limit.minimum = vec( said["min"] ); limit.maximum = vec( said["max"] );
					if ( ext::json::isArray( said["rest"] ) && said["rest"].size() >= 4 ) limit.rest = normalized( Quat{ said["rest"][0].as<float>( 0 ), said["rest"][1].as<float>( 0 ), said["rest"][2].as<float>( 0 ), said["rest"][3].as<float>( 1 ) } );
				}
				chain.driven.emplace_back( drive( chain.joints[i] ) );
			}
			for ( auto& before : old ) if ( before.name == chain.name ) {
				chain.targeted = before.targeted; chain.target = before.target; chain.weight = before.weight;
				chain.rotated = before.rotated; chain.rotation = before.rotation; chain.rotationWeight = before.rotationWeight;
			}
			rig.chains.emplace_back( std::move( chain ) );
		});

		if ( hasSprings ) ext::json::forEach( graph.metadata["springs"], [&]( ext::json::Value& entry ) {
			auto it = nodes.find( entry["bone"].as<uf::stl::string>( "" ) );
			if ( it == nodes.end() ) {
				UF_MSG_WARNING( "Spring bone '{}' is not a node of the graph: not used", entry["bone"].as<uf::stl::string>( "" ) );
				return;
			}
			pod::Rig::Spring spring;
			spring.node = it->second;
			auto& bone = spring.bone;
			bone.flags = entry["flags"].as<uint32_t>( bone.flags );
			bone.left = vec( entry["axes"]["left"], bone.left ); bone.up = vec( entry["axes"]["up"], bone.up ); bone.forward = vec( entry["axes"]["forward"], bone.forward );
			bone.length = entry["length"].as<float>( bone.length );
			bone.gravity = entry["gravity"].as<float>( bone.gravity );
			::pair( entry["yaw"], bone.yawStiffness, bone.yawDamping );
			::pair( entry["pitch"], bone.pitchStiffness, bone.pitchDamping );
			::pair( entry["along"], bone.alongStiffness, bone.alongDamping );
			bone.angleLimit = entry["angle"].as<float>( bone.angleLimit );
			::pair( entry["yawLimit"], bone.minYaw, bone.maxYaw );
			::pair( entry["pitchLimit"], bone.minPitch, bone.maxPitch );
			bone.baseGravity = entry["base"]["gravity"].as<float>( 0.0f );
			bone.baseStiffness = entry["base"]["stiffness"].as<float>( 0.0f );
			bone.baseDamping = entry["base"]["damping"].as<float>( 0.0f );
			bone.baseMinimum = vec( entry["base"]["min"] ); bone.baseMaximum = vec( entry["base"]["max"] ); bone.baseFriction = vec( entry["base"]["friction"] );
			spring.driven = drive( spring.node );
			spring.colliders = collidersOf( entry["colliders"] );
			rig.springs.emplace_back( std::move( spring ) );
		});

		if ( hasGroups ) ext::json::forEach( graph.metadata["springChains"], [&]( ext::json::Value& entry ) {
			pod::Rig::Group group;
			group.name = entry["name"].as<uf::stl::string>( "" );
			group.colliders = collidersOf( entry["colliders"] );
			// (what every bone has unless it says otherwise)
			pod::SpringLink common;
			common.stiffness = entry["stiffness"].as<float>( common.stiffness );
			common.drag = entry["drag"].as<float>( common.drag );
			common.gravity = entry["gravity"].as<float>( common.gravity );
			common.gravityDirection = vec( entry["gravityDir"], common.gravityDirection );
			common.radius = entry["radius"].as<float>( common.radius );
			if ( ext::json::isArray( entry["bones"] ) ) ext::json::forEach( entry["bones"], [&]( ext::json::Value& said ){
				const int32_t node = ::nodeRef( graph, ext::json::isObject( said ) ? said["node"] : said, nodes );
				if ( node < 0 ) return;
				pod::Rig::Group::Bone bone;
				bone.node = node;
				bone.link = common;
				if ( ext::json::isObject( said ) ) {
					bone.link.stiffness = said["stiffness"].as<float>( bone.link.stiffness );
					bone.link.drag = said["drag"].as<float>( bone.link.drag );
					bone.link.gravity = said["gravity"].as<float>( bone.link.gravity );
					bone.link.gravityDirection = vec( said["gravityDir"], bone.link.gravityDirection );
					bone.link.radius = said["radius"].as<float>( bone.link.radius );
				}
				// the tail: where the first child is, in the bone's own axes; with no child (or one on top of it) a short way on from the bone, away from its parent
				auto& transform = graph.nodes[node].transform;
				Vec toward = {};
				float distance = 0.0f;
				int32_t child = !graph.nodes[node].children.empty() ? graph.nodes[node].children[0] : -1;
				if ( !::validNode( graph, child ) ) { // (a graph whose nodes do not list their children: the first node that has this one for its parent)
					child = -1;
					for ( size_t i = 0; i < graph.nodes.size(); ++i ) if ( graph.nodes[i].parent == node ) { child = (int32_t) i; break; }
				}
				if ( ::validNode( graph, child ) ) {
					toward = graph.nodes[child].transform.position;
					distance = length( toward );
				}
				if ( distance < 1.0e-6f ) {
					distance = 0.07f;
					toward = length( transform.position ) > 1.0e-6f ? rotated( conj( transform.orientation ), transform.position ) : Vec{ 0, 1, 0 };
				}
				bone.axis = scaled( toward, 1.0f / std::max( length( toward ), 1.0e-9f ) );
				bone.length = distance;
				bone.driven = drive( node );
				group.bones.emplace_back( std::move( bone ) );
			});
			if ( !group.bones.empty() ) rig.groups.emplace_back( std::move( group ) );
		});
		// where each animation has a chain on the ground
		if ( graph.metadata.contains( "rig" ) && ext::json::isObject( graph.metadata["rig"]["rules"] ) ) ext::json::forEach( graph.metadata["rig"]["rules"], [&]( const uf::stl::string& animation, ext::json::Value& list ) {
			if ( !ext::json::isArray( list ) ) return;
			ext::json::forEach( list, [&]( ext::json::Value& entry ) {
				pod::Rig::Rule rule;
				bool found = false;
				for ( size_t i = 0; i < rig.chains.size(); ++i ) if ( rig.chains[i].name == entry["chain"].as<uf::stl::string>( "" ) ) { rule.chain = i; found = true; }
				if ( !found ) return;
				rule.type = entry["type"].as<int32_t>( 3 );
				rule.start = entry["start"].as<float>( 0.0f ); rule.peak = entry["peak"].as<float>( 0.0f );
				rule.tail = entry["tail"].as<float>( 1.0f ); rule.end = entry["end"].as<float>( 1.0f );
				rig.rules[animation].emplace_back( rule );
			});
		});

		// feet on the ground
		if ( graph.metadata.contains( "rig" ) && ext::json::isObject( graph.metadata["rig"]["ground"] ) ) {
			auto& said = graph.metadata["rig"]["ground"];
			auto& ground = rig.ground;
			if ( ext::json::isArray( said["feet"] ) ) ext::json::forEach( said["feet"], [&]( ext::json::Value& name ){
				for ( size_t i = 0; i < rig.chains.size(); ++i ) if ( rig.chains[i].name == name.as<uf::stl::string>( "" ) ) ground.feet.emplace_back( i );
			});
			ground.probe = said["probe"].as<float>( ground.probe );
			ground.margin = said["margin"].as<float>( ground.margin );
			ground.rate = said["rate"].as<float>( ground.rate );
			ground.floor = said["floor"].as<float>( ground.floor );
			ground.align = said["align"].as<bool>( ground.align );
			ground.lock = said["lock"].as<bool>( ground.lock );
			// (the body: the node that is said, or the one that the legs hang from when it is one)
			ground.body = said.contains( "body" ) ? ::nodeRef( graph, said["body"], nodes ) : -1;
			if ( ground.body < 0 && !ground.feet.empty() ) {
				ground.body = graph.nodes[rig.chains[ground.feet[0]].joints[0]].parent;
				for ( auto i : ground.feet ) if ( graph.nodes[rig.chains[i].joints[0]].parent != ground.body ) ground.body = -1;
			}
			if ( ground.body >= 0 ) ground.bodyDriven = drive( ground.body );
			ground.enabled = !ground.feet.empty();
		}
		UF_MSG_DEBUG_IN( Asset, "Rig: {} chains and {} spring bones ({} nodes of them)", rig.chains.size(), rig.springs.size(), rig.driven.size() );
		return restored;
	}

	bool ragdolled( pod::Graph& graph, int32_t node ) {
		return ::validNode( graph, node ) && graph.nodes[node].entity && graph.nodes[node].entity->hasComponent<pod::PhysicsBody>();
	}

	// takes a node: what the animation had it at is kept, and it is given what the stage made of it
	void drive( pod::Graph& graph, size_t index, const Quat& rotation, const Vec* position = NULL ) {
		auto& d = graph.rig.driven[index];
		auto& transform = graph.nodes[d.node].transform;
		if ( !d.valid ) { d.base = transform.orientation; d.basePosition = transform.position; }
		transform.orientation = rotation;
		if ( position ) transform.position = *position;
		d.written = transform.orientation;
		d.writtenPosition = transform.position;
		d.valid = true;
		graph.rig.active = true;
	}

	// the turn that takes one orthonormal set of axes to another (they are both left handed, or both right handed, so it is a rotation)
	Quat turnBetween( const pod::SpringFrame& from, const pod::SpringFrame& to ) {
		const Vec a[3] = { from.left, from.up, from.forward }, b[3] = { to.left, to.up, to.forward };
		float m[3][3] = {};
		// (the matrix is the sum over the three axes of `to` times `from` transposed: row i, column j)
		auto comp = []( const Vec& v, int k ) { return k == 0 ? v.x : k == 1 ? v.y : v.z; };
		for ( int i = 0; i < 3; ++i ) for ( int j = 0; j < 3; ++j ) m[i][j] = comp( b[0], i ) * comp( a[0], j ) + comp( b[1], i ) * comp( a[1], j ) + comp( b[2], i ) * comp( a[2], j );
		Quat q;
		const float trace = m[0][0] + m[1][1] + m[2][2];
		if ( trace > 0.0f ) {
			const float s = std::sqrt( trace + 1.0f ) * 2.0f;
			q = { ( m[2][1] - m[1][2] ) / s, ( m[0][2] - m[2][0] ) / s, ( m[1][0] - m[0][1] ) / s, 0.25f * s };
		} else if ( m[0][0] > m[1][1] && m[0][0] > m[2][2] ) {
			const float s = std::sqrt( 1.0f + m[0][0] - m[1][1] - m[2][2] ) * 2.0f;
			q = { 0.25f * s, ( m[0][1] + m[1][0] ) / s, ( m[0][2] + m[2][0] ) / s, ( m[2][1] - m[1][2] ) / s };
		} else if ( m[1][1] > m[2][2] ) {
			const float s = std::sqrt( 1.0f + m[1][1] - m[0][0] - m[2][2] ) * 2.0f;
			q = { ( m[0][1] + m[1][0] ) / s, 0.25f * s, ( m[1][2] + m[2][1] ) / s, ( m[0][2] - m[2][0] ) / s };
		} else {
			const float s = std::sqrt( 1.0f + m[2][2] - m[0][0] - m[1][1] ) * 2.0f;
			q = { ( m[0][2] + m[2][0] ) / s, ( m[1][2] + m[2][1] ) / s, 0.25f * s, ( m[1][0] - m[0][1] ) / s };
		}
		return normalized( q );
	}

	bool sameFrame( const pod::SpringFrame& a, const pod::SpringFrame& b, float tolerance ) {
		return length( minus( a.position, b.position ) ) <= tolerance && length( minus( a.forward, b.forward ) ) <= 1.0e-5f && length( minus( a.up, b.up ) ) <= 1.0e-5f && length( minus( a.left, b.left ) ) <= 1.0e-5f;
	}
}

namespace {
	void claim( pod::Graph& graph, size_t index );
	void commit( pod::Graph& graph, size_t index );

	// A foot lock: the animation that is playing says when the foot of a chain is down (its rule, in cycles: down from `peak` to `tail`, let go of by `end`). From the moment it is down the foot is held where it was put,
	// in the world, which is what it would be if the entity went the animation's pace; it is let go of as the rule's weight falls, so it comes back to the animation's own foot. `target` is where the animation
	// (and the ground) have the foot, and is changed to where it is held. False when the animation has no rule for the chain, or the foot is not down
	bool lockFoot( pod::Graph& graph, size_t index, pod::Rig::Chain& chain, Vec& target ) {
		auto& storage = uf::graph::getStorage( graph );
		chain.latched = chain.latched && !graph.sequence.empty();
		if ( graph.sequence.empty() ) return false;
		auto animation = storage.animations.map.find( graph.sequence.front() );
		if ( animation == storage.animations.map.end() || animation->second.end <= 0.0f ) { chain.latched = false; return false; }
		auto rules = graph.rig.rules.find( animation->second.name );
		if ( rules == graph.rig.rules.end() ) { chain.latched = false; return false; }
		for ( auto& rule : rules->second ) {
			if ( rule.chain != index ) continue;
			// (where it is in the cycle; a rule that goes past the end of it is the cycle after)
			float p = std::clamp( animation->second.cur / animation->second.end, 0.0f, 1.0f );
			if ( rule.end > 1.0f && p < rule.start ) p += 1.0f;
			float weight = 0.0f;
			if ( p >= rule.peak && p <= rule.tail ) {
				weight = 1.0f;
				if ( !chain.latched ) { chain.latch = target; chain.latched = true; }
			} else if ( p > rule.tail && p < rule.end ) {
				const float a = 1.0f - ( p - rule.tail ) / std::max( rule.end - rule.tail, 1.0e-4f );
				weight = a * a * ( 3.0f - 2.0f * a );
			}
			if ( !chain.latched || weight <= 0.0f ) { chain.latched = false; return false; }
			if ( length( minus( chain.latch, target ) ) > 0.75f ) { chain.latched = false; return false; } // (too far from where the animation has it: the entity was moved, or the animation changed)
			target = plus( target, scaled( minus( chain.latch, target ), weight ) );
			return true;
		}
		chain.latched = false;
		return false;
	}

	// The feet on the ground: for each foot the animation has on it (or near it), where the ground is under it, and the body lowered to the foot that goes lowest
	void groundFeet( pod::Graph& graph, float delta ) {
		auto& rig = graph.rig;
		auto& ground = rig.ground;
		const Frame armature = ::armature( graph );
		const float floor = armature.p.y - ground.floor * armature.s; // (the level the animation was made on)
		const float follow = 1.0f - std::exp( -ground.rate * delta );
		const pod::World& world = ground.world ? *ground.world : uf::physics::getWorld();
		float lowest = 0.0f;
		for ( auto index : ground.feet ) {
			auto& chain = rig.chains[index];
			chain.grounded = false;
			if ( ( chain.targeted && chain.weight > 0.0f ) || chain.joints.empty() ) continue;

			const Frame foot = ::frameOf( graph, chain.joints.back() );
			const float sole = chain.sole * foot.s;
			const float clearance = foot.p.y - floor - sole; // (how far off the floor the animation has the sole)
			float lift = 0.0f, weight = 0.0f;
			Vec normal = { 0, 1, 0 };
			// (the ground under it: from a way above the foot to a way below)
			const pod::RayQuery hit = uf::physics::rayCast( pod::Ray{ Vec{ foot.p.x, foot.p.y + ground.probe, foot.p.z }, Vec{ 0, -1, 0 } }, world, NULL, ground.probe * 2.0f, pod::Collider::CATEGORY_STATIC | pod::Collider::CATEGORY_DYNAMIC );
			if ( hit.hit ) {
				const float level = hit.contact.point.y;
				weight = std::clamp( 1.0f - clearance / std::max( ground.margin, 1.0e-4f ), 0.0f, 1.0f );
				if ( weight > 0.0f ) lift = std::max( foot.p.y + ( level - floor ) * weight, level + sole ) - foot.p.y; // (and never into the ground)
				normal = hit.contact.normal.y < 0.0f ? scaled( hit.contact.normal, -1.0f ) : hit.contact.normal;
			}
			// (what it was a moment ago and what it is now, so a foot that steps off an edge does not jump)
			chain.lift += ( lift - chain.lift ) * follow;
			chain.groundWeight += ( weight - chain.groundWeight ) * follow;
			chain.normal = { chain.normal.x + ( normal.x - chain.normal.x ) * follow, chain.normal.y + ( normal.y - chain.normal.y ) * follow, chain.normal.z + ( normal.z - chain.normal.z ) * follow };
			const float size = length( chain.normal );
			if ( size > 1.0e-6f ) chain.normal = scaled( chain.normal, 1.0f / size ); else chain.normal = { 0, 1, 0 };
			lowest = std::min( lowest, chain.lift );
			Vec target = { foot.p.x, foot.p.y + chain.lift, foot.p.z };
			const bool locked = ground.lock && ::lockFoot( graph, index, chain, target ); // (where the animation has it down it stays where it was put)
			if ( !locked && std::fabs( chain.lift ) < 1.0e-4f && chain.groundWeight < 1.0e-3f ) continue;

			chain.grounded = true;
			chain.groundTarget = target;
			// (turned to the slope: the turn that takes up to the normal, by how much the foot is on the ground)
			const Quat toSlope = uf::quaternion::unitVectors( Vec{ 0, 1, 0 }, chain.normal );
			const float w = std::clamp( chain.groundWeight, 0.0f, 1.0f );
			const Quat part = normalized( Quat{ toSlope.x * w, toSlope.y * w, toSlope.z * w, 1.0f + ( toSlope.w - 1.0f ) * w } );
			chain.groundRotation = normalized( mul( part, foot.q ) );
		}
		// the body goes down to the lowest foot, by how far (it never goes up: the capsule is on the highest ground there is)
		ground.drop += ( lowest - ground.drop ) * follow;
		if ( ground.body >= 0 && std::fabs( ground.drop ) > 1.0e-5f ) {
			::claim( graph, ground.bodyDriven );
			auto& node = graph.nodes[ground.body];
			const Frame parent = ::frameOf( graph, node.parent );
			node.transform.position = plus( node.transform.position, scaled( rotated( conj( parent.q ), Vec{ 0, ground.drop, 0 } ), 1.0f / parent.s ) );
			::commit( graph, ground.bodyDriven );
		}
	}

	// takes a node for the stage without changing it: what the animation has it at is kept
	void claim( pod::Graph& graph, size_t index ) {
		auto& d = graph.rig.driven[index];
		auto& transform = graph.nodes[d.node].transform;
		if ( !d.valid ) { d.base = transform.orientation; d.basePosition = transform.position; d.valid = true; }
		graph.rig.active = true;
	}
	void commit( pod::Graph& graph, size_t index ) {
		auto& d = graph.rig.driven[index];
		auto& transform = graph.nodes[d.node].transform;
		d.written = transform.orientation;
		d.writtenPosition = transform.position;
	}

	// A group of bones of the VRM kind: each bone's tail is a Verlet point, in steps of a sixtieth of a second (what the content was made for), and the bone is turned from where the animation has it to point at it
	void stepGroups( pod::Graph& graph, float delta ) {
		auto& rig = graph.rig;
		const float tick = 1.0f / 60.0f;
		for ( auto& group : rig.groups ) {
			// the steps of this frame (a frame that is shorter than one is a step that is not taken yet: the bones are where they were)
			group.accumulated += std::min( delta, 0.1f );
			int steps = std::min( (int) ( group.accumulated / tick ), 4 );
			group.accumulated = steps == 4 ? 0.0f : group.accumulated - steps * tick;

			pod::SpringCollider touched[16];
			size_t touching = 0;
			for ( auto index : group.colliders ) if ( touching < 16 ) touched[touching++] = rig.colliders[index].world;

			// a group that was carried somewhere (or has been out of the picture) starts again from where it is
			const Frame root = ::frameOf( graph, group.bones[0].node );
			bool restart = delta > 0.5f;
			if ( group.hasLast ) {
				float reach = 0.0f;
				for ( auto& bone : group.bones ) reach += bone.length;
				restart = restart || length( minus( root.p, group.lastRoot ) ) > std::max( 1.0f, reach * root.s * 2.0f );
			}
			group.lastRoot = root.p;
			group.hasLast = true;
			if ( restart ) for ( auto& bone : group.bones ) { bone.tail.initialized = false; bone.delta = { 0, 0, 0, 1 }; }

			for ( auto& bone : group.bones ) ::claim( graph, bone.driven );
			for ( int s = 0; s < std::max( steps, 1 ); ++s ) {
				const bool simulate = s < steps;
				for ( auto& bone : group.bones ) {
					auto& node = graph.nodes[bone.node];
					const Frame parent = ::frameOf( graph, node.parent );
					const Quat base = rig.driven[bone.driven].base; // (the animation's, not what the last step left)
					const Quat restWorld = normalized( mul( parent.q, base ) );
					const Vec origin = plus( parent.p, rotated( parent.q, scaled( node.transform.position, parent.s ) ) );
					const Vec direction = rotated( restWorld, bone.axis );
					const float size = bone.length * parent.s * ( std::fabs( node.transform.scale.x ) > 1.0e-6f ? node.transform.scale.x : 1.0f );
					if ( simulate ) {
						const Vec tail = uf::physics::spring::step( bone.link, bone.tail, origin, direction, size, touched, touching, tick );
						bone.delta = uf::quaternion::unitVectors( direction, minus( tail, origin ) );
					}
					node.transform.orientation = normalized( mul( mul( mul( conj( parent.q ), bone.delta ), parent.q ), base ) );
				}
			}
			for ( auto& bone : group.bones ) ::commit( graph, bone.driven );
		}
	}
}

void uf::graph::solveRig( pod::Graph& graph, float delta ) {
	auto& rig = graph.rig;
	rig.active = ::resolve( graph ); // (a node that was put back when the metadata changed is a frame that has its joints made again)
	if ( rig.driven.empty() ) return;
	if ( uf::graph::flags( graph ).ragdolled ) return; // (the joints are the bodies')

	// what the stage made of a node last time is not what the animation has: a node that is as it was left is put back to where the animation had it, and one that is not has been animated again
	for ( auto& d : rig.driven ) {
		if ( !d.valid ) continue;
		auto& transform = graph.nodes[d.node].transform;
		if ( ::same( transform.orientation, d.written ) ) transform.orientation = d.base; else d.base = transform.orientation;
		if ( ::same( transform.position, d.writtenPosition ) ) transform.position = d.basePosition; else d.basePosition = transform.position;
		d.valid = false;
		rig.active = true;
	}

	// feet on the ground (the chains they are of, and the body)
	if ( rig.ground.enabled && delta > 0.0f ) ::groundFeet( graph, delta );
	else for ( auto& chain : rig.chains ) chain.grounded = false;

	// the chains that have a target
	for ( auto& chain : rig.chains ) {
		const bool asked = chain.targeted && chain.weight > 0.0f;
		if ( !asked && !chain.grounded ) continue;
		bool bodies = false;
		for ( auto node : chain.joints ) bodies = bodies || ::ragdolled( graph, node );
		if ( bodies ) continue;

		pod::IKChain ik;
		ik.joints.resize( chain.joints.size() );
		for ( size_t i = 0; i < chain.joints.size(); ++i ) {
			auto& transform = graph.nodes[chain.joints[i]].transform;
			ik.joints[i] = chain.limits[i];
			ik.joints[i].position = transform.position;
			ik.joints[i].rotation = transform.orientation;
		}
		// (the chain is solved in the space of its root's parent: the world's target and pole are brought there)
		const Frame base = ::frameOf( graph, graph.nodes[chain.joints[0]].parent );
		const Vec target = scaled( rotated( conj( base.q ), minus( asked ? chain.target : chain.groundTarget, base.p ) ), 1.0f / base.s );
		const Vec pole = rotated( ik.joints[0].rotation, chain.pole );
		const Quat tip = normalized( mul( conj( base.q ), asked ? chain.rotation : chain.groundRotation ) );
		uf::physics::ik::Options options;
		options.weight = asked ? chain.weight : 1.0f;
		if ( asked && chain.rotated ) { options.tipRotation = &tip; options.tipWeight = chain.rotationWeight; }
		else if ( !asked && rig.ground.align ) { options.tipRotation = &tip; options.tipWeight = 1.0f; } // (the ground's turn is already by its weight)
		uf::physics::ik::solve( ik, target, pole, options );
		for ( size_t i = 0; i < chain.joints.size(); ++i ) ::drive( graph, chain.driven[i], ik.joints[i].rotation );
	}

	// where what the bones are kept out of is now (after the chains: a collider on a bone that is placed by one is where it was placed)
	for ( auto& collider : rig.colliders ) {
		const Frame f = ::frameOf( graph, collider.node );
		collider.world.capsule = collider.local.capsule;
		collider.world.inside = collider.local.inside;
		collider.world.head = plus( f.p, rotated( f.q, scaled( collider.local.head, f.s ) ) );
		collider.world.tail = plus( f.p, rotated( f.q, scaled( collider.local.tail, f.s ) ) );
		collider.world.radius = collider.local.radius * f.s;
	}

	// the spring bones, on the pose the chains left
	if ( !rig.springs.empty() && delta > 0.0f ) {
		const Vec down = { 0, -1, 0 };
		const float tick = 1.0f / 90.0f;
		for ( auto& spring : rig.springs ) {
			if ( ::ragdolled( graph, spring.node ) ) continue;
			auto& node = graph.nodes[spring.node];
			const Frame world = ::frameOf( graph, spring.node );
			auto& bone = spring.bone;
			pod::SpringFrame goal;
			goal.position = world.p;
			goal.left = rotated( world.q, bone.left ); goal.up = rotated( world.q, bone.up ); goal.forward = rotated( world.q, bone.forward );

			// a bone that is somewhere else than it was (it was moved, or it has been out of the picture, or the frame took long): it starts again from where it is
			const float jump = std::max( 1.0f, bone.length * world.s * 10.0f );
			if ( spring.hasLast && length( minus( goal.position, spring.lastGoal.position ) ) > jump ) spring.state.initialized = false;
			if ( delta > 0.5f ) spring.state.initialized = false;
			const bool resting = spring.stillFrames >= 15 && spring.hasLast && ::sameFrame( goal, spring.lastGoal, 1.0e-6f );

			pod::SpringFrame out = goal;
			if ( !spring.state.initialized ) {
				uf::physics::spring::reset( bone, spring.state, goal, world.s );
				spring.stillFrames = 0;
				spring.delta = { 0, 0, 0, 1 };
				spring.offset = {};
			} else if ( resting ) {
				// (where it was: nothing moves it)
			} else {
				const float frame = std::min( delta, 0.05f );
				const int steps = std::clamp( (int) std::ceil( frame / tick ), 1, 6 );
				const float h = frame / steps;
				pod::SpringCollider touched[8]; // (what its tip is kept out of)
				size_t touching = 0;
				for ( auto index : spring.colliders ) if ( touching < 8 ) touched[touching++] = rig.colliders[index].world;
				for ( int k = 1; k <= steps; ++k ) {
					pod::SpringFrame g = goal; // (the goal comes to where it is over the steps, so a bone that was carried along gets pulled as it is)
					if ( spring.hasLast ) {
						const float a = (float) k / steps;
						g.position = plus( spring.lastGoal.position, scaled( minus( goal.position, spring.lastGoal.position ), a ) );
					}
					out = uf::physics::spring::step( bone, spring.state, g, world.s, down, h, touched, touching );
				}
				spring.stillFrames = uf::physics::spring::still( spring.state, 1.0e-3f ) ? spring.stillFrames + 1 : 0;
				spring.delta = ::turnBetween( goal, out );
				spring.offset = minus( out.position, goal.position );
			}
			spring.lastGoal = goal;
			spring.hasLast = true;

			// what it did, as the node's rotation (turned in the space of its parent) and its place
			const Frame parent = ::frameOf( graph, node.parent );
			const Quat local = normalized( mul( mul( mul( conj( parent.q ), spring.delta ), parent.q ), node.transform.orientation ) );
			if ( bone.flags & pod::SpringBone::BASE ) {
				const Vec position = plus( node.transform.position, scaled( rotated( conj( parent.q ), spring.offset ), 1.0f / parent.s ) );
				::drive( graph, spring.driven, local, &position );
			} else {
				::drive( graph, spring.driven, local );
			}
		}
	}

	// the groups of spring bones of the VRM kind
	if ( !rig.groups.empty() && delta > 0.0f ) ::stepGroups( graph, delta );

	// (the joints of the skins are made again from the nodes, which are not as they were)
	if ( rig.active ) {
		auto& storage = uf::graph::getStorage( graph );
		for ( auto& name : graph.skins ) storage.skins[name].settled = false;
	}
}

namespace {
	pod::Rig::Chain* chainOf( pod::Graph& graph, const uf::stl::string& name ) {
		if ( ::resolve( graph ) ) graph.rig.active = true;
		for ( auto& chain : graph.rig.chains ) if ( chain.name == name ) return &chain;
		return NULL;
	}
}

bool uf::graph::ikTarget( pod::Graph& graph, const uf::stl::string& name, const pod::Vector3f& world, float weight ) {
	auto* chain = ::chainOf( graph, name );
	if ( !chain ) return false;
	chain->targeted = true;
	chain->target = world;
	chain->weight = weight;
	return true;
}

bool uf::graph::ikRotation( pod::Graph& graph, const uf::stl::string& name, const pod::Quaternion<>& world, float weight ) {
	auto* chain = ::chainOf( graph, name );
	if ( !chain ) return false;
	chain->rotated = true;
	chain->rotation = world;
	chain->rotationWeight = weight;
	return true;
}

namespace {
	// the body that moves a joint (its own, or that of the nearest joint above it that has one: a hand's fingers go with it)
	pod::PhysicsBody* bodyOf( pod::Graph& graph, int32_t node ) {
		for ( size_t steps = 0; ::validNode( graph, node ) && steps < graph.nodes.size(); ++steps, node = graph.nodes[node].parent ) {
			auto* entity = graph.nodes[node].entity;
			if ( entity && entity->hasComponent<pod::PhysicsBody>() ) return &entity->getComponent<pod::PhysicsBody>();
		}
		return NULL;
	}
}

bool uf::graph::ragdollPin( pod::Graph& graph, const uf::stl::string& name, const pod::Vector3f& world, float frequency, float damping, float maxForce ) {
	auto* chain = ::chainOf( graph, name );
	if ( !chain || chain->joints.empty() ) return false;
	const int32_t node = chain->joints.back();
	auto* body = ::bodyOf( graph, node );
	if ( !body ) return false;
	auto* pin = uf::physics::findPin( *body );
	if ( !pin ) {
		// (held at the joint, where it is now; and the mass it is made to pull is the ragdoll's: what hangs from it by the joints)
		float mass = 0.0f;
		for ( auto& other : graph.nodes ) if ( other.entity && other.entity->hasComponent<pod::PhysicsBody>() ) {
			auto& b = other.entity->getComponent<pod::PhysicsBody>();
			if ( b.inverseMass > 0.0f ) mass += 1.0f / b.inverseMass;
		}
		const bool own = graph.nodes[node].entity && graph.nodes[node].entity->hasComponent<pod::PhysicsBody>() && &graph.nodes[node].entity->getComponent<pod::PhysicsBody>() == body;
		Vec joint = world;
		if ( own && body->transform ) joint = uf::transform::flatten( *body->transform ).position; // (the joint is the body's origin)
		else if ( graph.nodes[node].entity && graph.nodes[node].entity->hasComponent<pod::Transform<>>() ) joint = uf::transform::flatten( graph.nodes[node].entity->getComponent<pod::Transform<>>() ).position; // (a joint that goes with the body of one above it)
		pin = &uf::physics::pin( *body, joint, frequency, damping, mass, maxForce );
	}
	pin->pin.frequency = frequency;
	pin->pin.damping = damping;
	pin->pin.maxForce = maxForce;
	uf::physics::pinTarget( *pin, world );
	return true;
}

bool uf::graph::ragdollRelease( pod::Graph& graph, const uf::stl::string& name ) {
	::resolve( graph );
	bool found = false;
	for ( auto& chain : graph.rig.chains ) if ( !chain.joints.empty() && ( name.empty() || chain.name == name ) ) {
		auto* body = ::bodyOf( graph, chain.joints.back() );
		if ( body && uf::physics::findPin( *body ) ) { uf::physics::unpin( *body ); found = true; }
	}
	return found;
}

bool uf::graph::ikRelease( pod::Graph& graph, const uf::stl::string& name ) {
	if ( ::resolve( graph ) ) graph.rig.active = true;
	bool found = false;
	for ( auto& chain : graph.rig.chains ) if ( name.empty() || chain.name == name ) {
		chain.targeted = chain.rotated = false;
		found = true;
	}
	return found;
}
