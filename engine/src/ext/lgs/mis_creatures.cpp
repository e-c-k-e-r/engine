// What a creature is made of in the graph and the poses it is left in: the bones of its model, as nodes, and a rotation for each from a motion of the game (`MOTIONS.CRF`). Not a public header: see mis_internal.h
#if UF_USE_LGS
#include "mis_internal.h"

namespace impl {
	// A motion's rotation, as the game has it, is ours: the game turns a vector by the matrix of the conjugate of (w, x, y, z), and its axes are swapped for ours (y and z), which is a reflection and turns the other way again: that makes (x, z, y, w).
	// The ones that are not rotations (4407 of the 1.05 million are all zero, 282 are not of unit length) are no turn, and the length is taken out
	pod::Vector4f convertRotation( float w, float x, float y, float z ) {
		const float length2 = w * w + x * x + y * y + z * z;
		if ( !( length2 > 1.0e-12f ) ) return { 0.0f, 0.0f, 0.0f, 1.0f };
		const float s = 1.0f / std::sqrt( length2 );
		return { x * s, z * s, y * s, w * s };
	}

	// The database's actor for a creature type (shock/shkcr*.cpp: the humanoids, the rumbler, the monkey and shodan are humanoid ones; wrench and avatar are limbs of the player)
	int32_t actorOfCreature( int32_t type ) {
		static const int32_t actors[] = { 0, 1, 1, 0, 2, 3, 4, 0, 4, 0 };
		return 0 <= type && type < 10 ? actors[type] : 0;
	}

	// What a mission saved of its creatures (the CRET_SYSTEM chunk, creature.cpp:1643 cCreature::Write; version 10): a count of motion names that the saved motions refer to, then for each creature its object and kind, the structure of its skeleton (the torsos and limbs of its .cal file,
	// 268 and 302 bytes each), some numbers of its motor, and the state of its multiped: the joints, a quaternion for each (w, x, y, z) by joint id. For every corpse that has a pose these are the frame of the motion, which is how it was checked
	void parseCreatures( impl::DarkContext& ctx, const impl::DarkDBInvItem& item ) {
		uf::stl::reader reader( ctx.buffer, item.start(), item.len() );
		const uint8_t* data = ctx.buffer.data() + item.start();
		const size_t size = item.len();
		if ( size < 12 ) return;
		auto i32 = [&]( size_t at ) { int32_t v = 0; if ( at + 4 <= size ) memcpy( &v, data + at, 4 ); return v; };
		const int32_t swizzles = i32( 4 );
		if ( swizzles < 0 || swizzles > 100000 ) return;
		size_t at = 8 + 20 * (size_t) swizzles;
		const int32_t count = i32( at ); at += 4;
		for ( int32_t i = 0; i < count && i < 100000; ++i ) {
			if ( at + 16 > size ) break;
			const int32_t object = i32( at ), type = i32( at + 4 ), torsos = i32( at + 8 ), limbs = i32( at + 12 );
			if ( torsos < 0 || torsos > 16 || limbs < 0 || limbs > 32 ) break;
			at += 16 + 268 * (size_t) torsos + 302 * (size_t) limbs + 4 + 52 + 12 + 44;
			if ( at + 4 > size ) break;
			const int32_t bytes = i32( at ); at += 4;
			if ( bytes < 0 || at + (size_t) bytes > size ) break;
			// (a matrix, the number of joints, a map of them, a quaternion for each and the root's, a translation)
			if ( bytes >= 40 ) {
				const int32_t joints = i32( at + 36 );
				if ( 0 < joints && joints <= 255 && 36 + 4 + (size_t) joints + 16 * ( (size_t) joints + 1 ) + 12 == (size_t) bytes ) {
					auto& creature = ctx.creatures[object];
					creature.type = type;
					creature.rotations.resize( joints );
					for ( int32_t j = 0; j < joints; ++j ) {
						float q[4]; memcpy( q, data + at + 40 + joints + 16 * (size_t) j, 16 );
						creature.rotations[j] = impl::convertRotation( q[0], q[1], q[2], q[3] );
					}
				}
			}
			at += (size_t) bytes;
		}
	}

	// A motion: <name>.mi, which is the record of its header (the number of frames at 8 as a float, the number of components at 96, then 12 bytes for each: its kind (0 a rotation, 1 a translation), its joint and its entry),
	// and <name>_.mc: a count and the offsets of the entries, a rotation's being a (w, x, y, z) of floats for each frame. There is nothing more: no compression, and the game does not blend between frames
	namespace {
		struct MotionFiles { uf::stl::vector<uint8_t> info, data; int32_t frames = 0, components = 0, entries = 0, rate = 30; };
		bool openMotion( const uf::stl::string& motion, MotionFiles& files ) {
			uf::stl::string name = motion.substr( 0, strnlen( motion.c_str(), motion.size() ) );
			std::transform( name.begin(), name.end(), name.begin(), ::tolower );
			if ( !uf::io::exists( "MOT://" + name + ".mi" ) || !uf::io::readAsBuffer( files.info, "MOT://" + name + ".mi" ) ) return false;
			if ( !uf::io::exists( "MOT://" + name + "_.mc" ) || !uf::io::readAsBuffer( files.data, "MOT://" + name + "_.mc" ) ) return false;
			if ( files.info.size() < 112 || files.data.size() < 4 ) return false;
			float frames;
			memcpy( &frames, &files.info[8], 4 ); memcpy( &files.rate, &files.info[12], 4 ); memcpy( &files.components, &files.info[96], 4 ); memcpy( &files.entries, &files.data[0], 4 );
			files.frames = (int32_t) ( frames + 0.5f );
			return files.frames >= 1 && files.components >= 0 && files.entries >= 0 && files.info.size() >= 112 + (size_t) files.components * 12 && files.data.size() >= 4 + (size_t) files.entries * 4;
		}
		// the components that are rotations: the joint and the offset of its frames in the file
		template<typename F> void eachRotation( const MotionFiles& files, F&& use ) {
			for ( int32_t c = 0; c < files.components; ++c ) {
				int32_t kind, joint; uint32_t entry;
				memcpy( &kind, &files.info[112 + c * 12], 4 ); memcpy( &joint, &files.info[116 + c * 12], 4 ); memcpy( &entry, &files.info[120 + c * 12], 4 );
				if ( kind != 0 || (int32_t) entry >= files.entries ) continue; // (only the root has a translation, and a pose or an idle has none: it stays where it is)
				uint32_t offset; memcpy( &offset, &files.data[4 + entry * 4], 4 );
				use( joint, (size_t) offset );
			}
		}
	}

	bool readPose( const uf::stl::string& motion, float fraction, uf::stl::unordered_map<int32_t, pod::Vector4f>& rotations ) {
		MotionFiles files;
		if ( !impl::openMotion( motion, files ) ) return false;
		// the frame the game shows: the nearest one
		const int32_t frame = std::clamp( (int32_t) std::floor( fraction * ( files.frames - 1 ) + 0.5f ), 0, files.frames - 1 );
		impl::eachRotation( files, [&]( int32_t joint, size_t offset ) {
			const size_t at = offset + (size_t) frame * 16;
			if ( at + 16 > files.data.size() ) return;
			float q[4]; memcpy( q, &files.data[at], 16 );
			rotations[joint] = impl::convertRotation( q[0], q[1], q[2], q[3] );
		});
		return !rotations.empty();
	}

	bool readClip( const uf::stl::string& motion, MotionClip& clip ) {
		MotionFiles files;
		if ( !impl::openMotion( motion, files ) ) return false;
		clip.frames = files.frames;
		clip.fps = files.rate > 0 ? (float) files.rate : 30.0f;
		impl::eachRotation( files, [&]( int32_t joint, size_t offset ) {
			if ( offset + (size_t) files.frames * 16 > files.data.size() ) return;
			auto& track = clip.rotations.emplace_back();
			track.first = joint;
			track.second.reserve( files.frames );
			for ( int32_t f = 0; f < files.frames; ++f ) {
				float q[4]; memcpy( q, &files.data[offset + (size_t) f * 16], 16 );
				track.second.emplace_back( impl::convertRotation( q[0], q[1], q[2], q[3] ) );
			}
		});
		return clip.frames > 1 && !clip.rotations.empty();
	}

	// The bones of a creature: a node for each joint, hanging from the one the game says (the first from the creature's node), where the joint is relative to that, turned as the pose says; and the skin of
	// the creature's node, which joints they are, with what undoes the places they were in when the mesh was made. They are in the graph and not in its tree: nothing of them is an entity.
	// `buildCreature` goes through the graph's nodes' indices only: it adds to them
	void buildCreature( pod::Graph& graph, int32_t nodeID, const ext::lgs::Skeleton& skeleton, const uf::stl::unordered_map<int32_t, pod::Vector4f>& pose ) {
		auto& storage = uf::graph::getStorage( graph );
		const size_t count = skeleton.ids.size();
		const int32_t first = (int32_t) graph.nodes.size();
		const uf::stl::string creature = graph.nodes[nodeID].name;
		graph.nodes.resize( first + count );

		auto& name = graph.skins.emplace_back( FMT_FORMAT( "dark:creature:{}", nodeID ) );
		auto& skin = storage.skins[name];
		skin.name = creature;
		skin.joints.resize( count );
		skin.inverseBindMatrices.resize( count );
		skin.posed = true;

		for ( size_t k = 0; k < count; ++k ) {
			auto& node = graph.nodes[first + k];
			const int32_t parent = skeleton.parents[k];
			node.name = FMT_FORMAT( "{}_joint{}", creature, skeleton.ids[k] );
			node.index = first + (int32_t) k;
			node.parent = parent >= 0 ? first + parent : nodeID;
			node.transform.position = impl::convertPos_NewDark( skeleton.positions[k] - ( parent >= 0 ? skeleton.positions[parent] : pod::Vector3f{ 0, 0, 0 } ) );
			node.transform.scale = { 1, 1, 1 };
			if ( auto it = pose.find( skeleton.ids[k] ); it != pose.end() ) {
				// (a knot turns by a part of the joint's rotation: the way a part of it that way is the rotation of that part of the angle about the same axis)
				node.transform.orientation = skeleton.fractions[k] >= 1.0f ? it->second : uf::quaternion::normalize( uf::quaternion::slerp( pod::Vector4f{ 0, 0, 0, 1 }, it->second, skeleton.fractions[k] ) );
			}

			// (the model's skin is in the space of the rest pose, where no joint is turned: a joint is where the file puts it, with no turn)
			pod::Transform<> rest;
			rest.position = impl::convertPos_NewDark( skeleton.positions[k] );
			skin.joints[k] = node.index;
			skin.inverseBindMatrices[k] = uf::matrix::inverse( uf::transform::model( rest ) );
		}
		graph.nodes[nodeID].skin = (int32_t) graph.skins.size() - 1;
	}

	// A creature that plays a motion over and over (its idle): an animation of the nodes of its skin, a rotation track for each joint the motion turns, and for each knot of a stretchy joint the part of it that it turns by, in the graph's
	// players, from `phase` seconds in so that the creatures of a room are not in step. The motion is in place: the game's own moves a creature by its body, and the motion's translation of the root is left out
	void playCreature( pod::Graph& graph, int32_t nodeID, const ext::lgs::Skeleton& skeleton, const MotionClip& clip, const uf::stl::string& motion, float phase ) {
		auto& storage = uf::graph::getStorage( graph );
		const int32_t skinIndex = graph.nodes[nodeID].skin;
		if ( skinIndex < 0 || skinIndex >= (int32_t) graph.skins.size() ) return;
		auto& skin = storage.skins[graph.skins[skinIndex]];
		if ( skin.joints.size() != skeleton.ids.size() ) return;

		auto& name = graph.animations.emplace_back( FMT_FORMAT( "dark:creature:{}:{}", nodeID, motion ) );
		auto& animation = storage.animations[name];
		animation.name = motion;
		animation.start = 0.0f;
		animation.end = (float) ( clip.frames - 1 ) / clip.fps;
		animation.cur = animation.end > 0.0f ? std::fmod( phase, animation.end ) : 0.0f;

		for ( size_t k = 0; k < skeleton.ids.size(); ++k ) {
			const pod::Vector4f identity = { 0, 0, 0, 1 };
			auto track = std::find_if( clip.rotations.begin(), clip.rotations.end(), [&]( const auto& t ) { return t.first == skeleton.ids[k]; } );
			if ( track == clip.rotations.end() ) continue;
			auto& sampler = animation.samplers.emplace_back();
			sampler.interpolator = "LINEAR";
			sampler.inputs.reserve( clip.frames ); sampler.outputs.reserve( clip.frames );
			for ( int32_t f = 0; f < clip.frames; ++f ) {
				sampler.inputs.emplace_back( (float) f / clip.fps );
				const auto& q = track->second[f];
				sampler.outputs.emplace_back( skeleton.fractions[k] >= 1.0f ? q : uf::quaternion::normalize( uf::quaternion::slerp( identity, q, skeleton.fractions[k] ) ) );
			}
			auto& channel = animation.channels.emplace_back();
			channel.path = "rotation";
			channel.node = skin.joints[k];
			channel.sampler = (uint32_t) animation.samplers.size() - 1;
		}
		auto& player = graph.players.emplace_back();
		player.name = name;
		player.skin = skinIndex;
		player.loop = true;
	}
}

#endif
