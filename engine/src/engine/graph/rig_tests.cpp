// What runs on a skeleton after its animation: chains turned to a target and spring bones (`test GraphRig`)
#include <uf/engine/graph/graph.h>
#include <uf/utils/math/physics/impl.h>
#include <uf/utils/math/physics/common.h>
#include <uf/utils/tests/tests.h>

namespace {
	using Vec = pod::Vector3f;
	using Quat = pod::Quaternion<>;

	// a node that is the model (with the skin) and a limb of three joints along x, a unit from each other: nodes 1, 2 and 3
	struct Limb {
		pod::Graph::Storage storage;
		pod::Graph graph;
		Limb() {
			graph.storage = &storage;
			graph.metadata["renderer"]["skinned"] = true;
			graph.nodes.resize( 4 );
			for ( int32_t i = 0; i < 4; ++i ) {
				graph.nodes[i].index = i;
				graph.nodes[i].transform.orientation = { 0, 0, 0, 1 };
				graph.nodes[i].transform.scale = { 1, 1, 1 };
			}
			graph.nodes[0].skin = 0; graph.nodes[0].object = 0;
			graph.nodes[1].name = "shoulder"; graph.nodes[2].name = "elbow"; graph.nodes[3].name = "wrist";
			for ( int32_t i = 1; i < 4; ++i ) {
				graph.nodes[i].parent = i - 1;
				graph.nodes[i].transform.reference = &graph.nodes[i - 1].transform;
				graph.nodes[i].transform.position = i == 1 ? Vec{ 0, 0, 0 } : Vec{ 1, 0, 0 };
			}
			graph.skins.emplace_back( "skin" );
			auto& skin = storage.skins["skin"];
			skin.joints = { 1, 2, 3 };
			for ( int32_t i = 1; i < 4; ++i ) skin.inverseBindMatrices.emplace_back( uf::matrix::inverse( uf::transform::model( graph.nodes[i].transform ) ) );
		}
		~Limb() { for ( auto& node : graph.nodes ) node.transform.reference = NULL; }
		Vec place( int32_t node, const Vec& at = {} ) { return uf::matrix::multiply<float>( uf::transform::model( graph.nodes[node].transform ), at, 1.0f ); }
		// where a point of the skin goes through a joint (the wrist is the third)
		Vec through( size_t joint, const Vec& point ) { return uf::matrix::multiply<float>( storage.joints["0"][joint], point, 1.0f ); }
		void arm() {
			graph.metadata["ik"][0]["name"] = "arm";
			graph.metadata["ik"][0]["joints"][0] = "shoulder"; graph.metadata["ik"][0]["joints"][1] = "elbow"; graph.metadata["ik"][0]["joints"][2] = "wrist";
			graph.metadata["ik"][0]["pole"] = ext::json::array();
			graph.metadata["ik"][0]["pole"][0] = 0.0f; graph.metadata["ik"][0]["pole"][1] = -1.0f; graph.metadata["ik"][0]["pole"][2] = 0.0f;
			uf::graph::metadataChanged( graph );
		}
		float distance( const Vec& a, const Vec& b ) { const Vec d = { a.x - b.x, a.y - b.y, a.z - b.z }; return std::sqrt( d.x * d.x + d.y * d.y + d.z * d.z ); }
	};
}

TEST(GraphRig_AChainWithATargetIsTurnedToItAfterTheAnimation, {
	Limb limb;
	limb.arm();
	EXPECT_FALSE( uf::graph::ikTarget( limb.graph, "leg", { 0, 0, 0 } ) ); // (there is no such chain)
	EXPECT_TRUE( uf::graph::ikTarget( limb.graph, "arm", { 1, 1, 0 } ) );
	uf::graph::updateAnimation( limb.graph, 0.016f );
	EXPECT_NEAR( limb.distance( limb.place( 3 ), { 1, 1, 0 } ), 0.0f, 1.0e-4f ); // (the wrist is where it was sent)
	EXPECT_NEAR( limb.distance( limb.place( 2 ), { 1, 0, 0 } ), 0.0f, 1.0e-4f ); // (and the elbow went down, as the pole says)
	EXPECT_NEAR( limb.distance( limb.through( 2, { 2, 0, 0 } ), { 1, 1, 0 } ), 0.0f, 1.0e-4f ); // (the skin follows: the point that was at the wrist is where the wrist is)
})

TEST(GraphRig_AReleasedChainIsBackInThePoseOfTheAnimation, {
	Limb limb;
	limb.arm();
	uf::graph::ikTarget( limb.graph, "arm", { 1, 1, 0 } );
	uf::graph::updateAnimation( limb.graph, 0.016f );
	EXPECT_GT( limb.distance( limb.place( 3 ), { 2, 0, 0 } ), 0.5f );
	EXPECT_TRUE( uf::graph::ikRelease( limb.graph, "arm" ) );
	uf::graph::updateAnimation( limb.graph, 0.016f );
	EXPECT_NEAR( limb.distance( limb.place( 3 ), { 2, 0, 0 } ), 0.0f, 1.0e-5f );
	EXPECT_NEAR( limb.distance( limb.through( 2, { 2, 0, 0 } ), { 2, 0, 0 } ), 0.0f, 1.0e-5f ); // (and its joints are the animation's again)
	EXPECT_TRUE( limb.graph.rig.active ); // (the frame it was put back in is one that has its joints made again)
	uf::graph::updateAnimation( limb.graph, 0.016f );
	EXPECT_FALSE( limb.graph.rig.active ); // (and the one after has nothing to do)
})

// the animation puts a node where it has it each frame it animates it: what the chain is solved from is that, and the frame after, not what the chain left there
TEST(GraphRig_AChainStartsEachFrameFromTheAnimationNotFromItsLastSolution, {
	Limb limb;
	limb.arm();
	auto& chain = limb.graph.rig;
	(void) chain;
	uf::graph::ikTarget( limb.graph, "arm", { 1, 1, 0 }, 0.5f ); // (half of the way from the pose)
	uf::graph::updateAnimation( limb.graph, 0.016f );
	const Vec first = limb.place( 3 );
	for ( int i = 0; i < 5; ++i ) uf::graph::updateAnimation( limb.graph, 0.016f ); // (nothing animates: it must not go on, half of the way from where it got to)
	EXPECT_NEAR( limb.distance( limb.place( 3 ), first ), 0.0f, 1.0e-4f );

	// an animation that turns the shoulder: the next frame's pose is that and the weight is of the way to the target from it
	limb.graph.nodes[1].transform.orientation = uf::quaternion::axisAngle( Vec{ 0, 0, 1 }, 0.4f );
	uf::graph::updateAnimation( limb.graph, 0.016f );
	const Vec second = limb.place( 3 );
	EXPECT_GT( limb.distance( second, first ), 0.01f );
	limb.graph.nodes[1].transform.orientation = uf::quaternion::axisAngle( Vec{ 0, 0, 1 }, 0.4f ); // (the animation again, as it would the next frame)
	uf::graph::updateAnimation( limb.graph, 0.016f );
	EXPECT_NEAR( limb.distance( limb.place( 3 ), second ), 0.0f, 1.0e-4f );
})

TEST(GraphRig_AChainThatDoesNotNameJointsThatAreEachTheChildOfTheOneBeforeIsNotUsed, {
	Limb limb;
	limb.graph.metadata["ik"][0]["name"] = "bad";
	limb.graph.metadata["ik"][0]["joints"][0] = "shoulder"; limb.graph.metadata["ik"][0]["joints"][1] = "wrist"; // (the wrist is the elbow's child)
	limb.graph.metadata["ik"][1]["name"] = "missing";
	limb.graph.metadata["ik"][1]["joints"][0] = "shoulder"; limb.graph.metadata["ik"][1]["joints"][1] = "nothing";
	uf::graph::metadataChanged( limb.graph );
	EXPECT_FALSE( uf::graph::ikTarget( limb.graph, "bad", { 0, 1, 0 } ) );
	EXPECT_FALSE( uf::graph::ikTarget( limb.graph, "missing", { 0, 1, 0 } ) );
	uf::graph::updateAnimation( limb.graph, 0.016f );
	EXPECT_NEAR( limb.distance( limb.place( 3 ), { 2, 0, 0 } ), 0.0f, 1.0e-6f );
})

TEST(GraphRig_AJointsLimitsComeFromTheMetadata, {
	Limb limb;
	limb.arm();
	// the elbow is a hinge that bends one way only (about z, up to 2.5 radians)
	auto& limits = limb.graph.metadata["ik"][0]["limits"]["elbow"];
	for ( int i = 0; i < 3; ++i ) { limits["min"][i] = 0.0f; limits["max"][i] = i == 2 ? 2.5f : 0.0f; }
	limb.graph.metadata["ik"][0]["pole"][1] = 1.0f; // (the pole puts the elbow up: the shoulder rolls to have the hinge go the way it can)
	uf::graph::metadataChanged( limb.graph );
	uf::graph::ikTarget( limb.graph, "arm", { 1, -1, 0 } );
	uf::graph::updateAnimation( limb.graph, 0.016f );
	EXPECT_NEAR( limb.distance( limb.place( 3 ), { 1, -1, 0 } ), 0.0f, 1.0e-3f );
	Vec bend = uf::physics::ik::rotationVector( limb.graph.nodes[2].transform.orientation );
	EXPECT_GE( bend.z, -1.0e-5f );
	EXPECT_NEAR( std::fabs( bend.x ) + std::fabs( bend.y ), 0.0f, 1.0e-3f );

	// a hinge that cannot bend as far as the target needs: the end is short of it
	limb.graph.metadata["ik"][0]["limits"]["elbow"]["max"][2] = 0.3f;
	uf::graph::metadataChanged( limb.graph );
	uf::graph::updateAnimation( limb.graph, 0.016f );
	EXPECT_GT( limb.distance( limb.place( 3 ), { 1, -1, 0 } ), 0.3f );
	EXPECT_LE( uf::physics::ik::rotationVector( limb.graph.nodes[2].transform.orientation ).z, 0.3f + 1.0e-4f );
})

TEST(GraphRig_ARagdolledGraphIsLeftToItsBodies, {
	Limb limb;
	limb.arm();
	uf::graph::ikTarget( limb.graph, "arm", { 1, 1, 0 } );
	uf::graph::flags( limb.graph ); // (the flags are made before the rigger says it has)
	limb.graph.flags.ragdolled = true;
	uf::graph::updateAnimation( limb.graph, 0.016f );
	EXPECT_NEAR( limb.distance( limb.place( 3 ), { 2, 0, 0 } ), 0.0f, 1.0e-6f );
})

namespace {
	// the elbow as a spring bone: it points along its own x, its up is y, and its left is -z (a right handed set)
	void jiggle( Limb& limb, float gravity ) {
		auto& spring = limb.graph.metadata["springs"][0];
		spring["bone"] = "elbow";
		spring["flags"] = (uint32_t) 1;
		const float left[3] = { 0, 0, -1 }, up[3] = { 0, 1, 0 }, forward[3] = { 1, 0, 0 };
		for ( int i = 0; i < 3; ++i ) { spring["axes"]["left"][i] = left[i]; spring["axes"]["up"][i] = up[i]; spring["axes"]["forward"][i] = forward[i]; }
		spring["length"] = 1.0f;
		spring["gravity"] = gravity;
		for ( auto axis : { "yaw", "pitch", "along" } ) { spring[axis][0] = 100.0f; spring[axis][1] = 8.0f; }
		uf::graph::metadataChanged( limb.graph );
	}
}

TEST(GraphRig_ASpringBoneSagsUnderItsGravityAndSettles, {
	Limb limb;
	jiggle( limb, 9.81f );
	for ( int i = 0; i < 60 * 8; ++i ) uf::graph::updateAnimation( limb.graph, 1.0f / 60.0f );
	// (the wrist is the tip: it hangs by g / k below where it was, a bone's length along)
	EXPECT_NEAR( limb.place( 3 ).y, -9.81f / 100.0f, 3.0e-3f );
	EXPECT_NEAR( limb.distance( limb.place( 2 ), { 1, 0, 0 } ), 0.0f, 1.0e-4f ); // (the bone's own place does not move: it turns)
	EXPECT_NEAR( limb.distance( limb.through( 1, { 2, 0, 0 } ), limb.place( 3 ) ), 0.0f, 1.0e-3f ); // (and the skin goes with it)
})

TEST(GraphRig_ASpringBoneThatWasMovedFarStartsAgainFromWhereItIs, {
	Limb limb;
	jiggle( limb, 0.0f );
	for ( int i = 0; i < 30; ++i ) uf::graph::updateAnimation( limb.graph, 1.0f / 60.0f );
	limb.graph.nodes[1].transform.position = { 50, 0, 0 }; // (carried off, in a frame)
	uf::graph::updateAnimation( limb.graph, 1.0f / 60.0f );
	EXPECT_NEAR( limb.distance( limb.place( 3 ), { 52, 0, 0 } ), 0.0f, 1.0e-3f ); // (it did not swing there: the bone was not left behind)
})

TEST(GraphRig_ASpringBoneGoesOnTheGoalInTheEntityWhenItMoves, {
	// a bone that is carried sideways lags, then catches up
	Limb limb;
	jiggle( limb, 0.0f );
	float worst = 0.0f;
	for ( int i = 0; i < 90; ++i ) {
		limb.graph.nodes[1].transform.position = { 0, 0, i * 0.02f }; // (two metres a second along z)
		uf::graph::updateAnimation( limb.graph, 1.0f / 60.0f );
		worst = std::max( worst, std::fabs( limb.place( 3 ).z - limb.graph.nodes[1].transform.position.z ) );
	}
	EXPECT_GT( worst, 0.01f ); // (it lagged)
	for ( int i = 0; i < 240; ++i ) uf::graph::updateAnimation( limb.graph, 1.0f / 60.0f );
	EXPECT_NEAR( limb.place( 3 ).z, limb.graph.nodes[1].transform.position.z, 2.0e-3f ); // (and it is back)
})

TEST(GraphRig_ASpringBoneAtRestIsNotSimulatedUntilTheGoalMoves, {
	Limb limb;
	jiggle( limb, 9.81f );
	for ( int i = 0; i < 60 * 10; ++i ) uf::graph::updateAnimation( limb.graph, 1.0f / 60.0f );
	EXPECT_GE( limb.graph.rig.springs[0].stillFrames, 15 );
	const Vec rest = limb.place( 3 );
	for ( int i = 0; i < 20; ++i ) uf::graph::updateAnimation( limb.graph, 1.0f / 60.0f );
	EXPECT_NEAR( limb.distance( limb.place( 3 ), rest ), 0.0f, 1.0e-6f );
	limb.graph.nodes[1].transform.position = { 0, 0, 0.1f }; // (the goal moves: it is simulated again)
	uf::graph::updateAnimation( limb.graph, 1.0f / 60.0f );
	EXPECT_LT( limb.graph.rig.springs[0].stillFrames, 15 );
})

// the graph is on an entity that puts it in the world: a target is the world's, and a spring bone lags behind what the entity does
TEST(GraphRig_ATargetIsInTheWorldAndTheEntityPutsTheGraphThere, {
	Limb limb;
	limb.arm();
	uf::Object entity;
	auto& transform = entity.getComponent<pod::Transform<>>();
	transform.position = { 10, 0, 5 };
	transform.orientation = uf::quaternion::axisAngle( Vec{ 0, 1, 0 }, (float) M_PI * 0.5f ); // (a quarter turn about up: the graph's x is the world's -z)
	limb.graph.root.entity = &entity;
	const Vec target = { 10.0f, 1.0f, 4.0f }; // (the world's: the graph's (1, 1, 0))
	uf::graph::ikTarget( limb.graph, "arm", target );
	uf::graph::updateAnimation( limb.graph, 0.016f );
	EXPECT_NEAR( limb.distance( limb.place( 3 ), { 1, 1, 0 } ), 0.0f, 1.0e-3f ); // (in the graph's own space)
	limb.graph.root.entity = NULL;
})

TEST(GraphRig_ASpringBoneLagsWhenItsEntityMovesAndNotWhenItDoesNot, {
	Limb limb;
	jiggle( limb, 0.0f );
	uf::Object entity;
	auto& transform = entity.getComponent<pod::Transform<>>();
	limb.graph.root.entity = &entity;
	for ( int i = 0; i < 60; ++i ) uf::graph::updateAnimation( limb.graph, 1.0f / 60.0f ); // (at rest)
	EXPECT_NEAR( limb.distance( limb.place( 3 ), { 2, 0, 0 } ), 0.0f, 1.0e-4f );
	float worst = 0.0f;
	for ( int i = 0; i < 60; ++i ) { // (carried along at three metres a second: the tip is pulled behind in the world, which is the graph's -z)
		transform.position = { 0, 0, i * 0.05f };
		uf::graph::updateAnimation( limb.graph, 1.0f / 60.0f );
		worst = std::max( worst, -limb.place( 3 ).z );
	}
	EXPECT_GT( worst, 0.02f );
	limb.graph.root.entity = NULL;
})

namespace {
	// the limb's first two joints as a group of spring bones of the VRM kind: each is turned to point at its tail, which is where its child is
	void strand( Limb& limb, float stiffness, float gravity, ext::json::Value bones ) {
		auto& group = limb.graph.metadata["springChains"][0];
		group["name"] = "strand";
		group["bones"] = bones;
		group["stiffness"] = stiffness;
		group["gravity"] = gravity;
		group["drag"] = 0.4f;
		uf::graph::metadataChanged( limb.graph );
	}
}

TEST(GraphRig_AGroupOfSpringBonesHangsWhereTheirPullsBalance, {
	Limb limb;
	ext::json::Value bones = ext::json::array();
	bones.emplace_back( "shoulder" ); bones.emplace_back( 2 ); // (a bone by its name, one by its index)
	strand( limb, 1.0f, 1.0f, bones );
	for ( int i = 0; i < 60 * 10; ++i ) uf::graph::updateAnimation( limb.graph, 1.0f / 60.0f );
	// (the first bone is a unit long, forward and down are equal pulls: it points at 45 degrees below x)
	EXPECT_NEAR( limb.distance( limb.place( 2 ), { std::sqrt( 0.5f ), -std::sqrt( 0.5f ), 0 } ), 0.0f, 5.0e-3f );
	EXPECT_NEAR( limb.distance( limb.place( 1 ), limb.place( 2 ) ), 1.0f, 1.0e-4f ); // (and it is as long as it was)
	EXPECT_NEAR( limb.distance( limb.place( 2 ), limb.place( 3 ) ), 1.0f, 1.0e-4f );
	EXPECT_NEAR( limb.distance( limb.through( 0, { 1, 0, 0 } ), limb.place( 2 ) ), 0.0f, 1.0e-3f ); // (the skin goes with it)
})

TEST(GraphRig_AGroupWithNoPullAndNoGravityIsLeftAsTheAnimationHasIt, {
	Limb limb;
	ext::json::Value bones = ext::json::array();
	bones.emplace_back( "shoulder" ); bones.emplace_back( "elbow" );
	strand( limb, 1.0f, 0.0f, bones );
	for ( int i = 0; i < 120; ++i ) uf::graph::updateAnimation( limb.graph, 1.0f / 60.0f );
	EXPECT_NEAR( limb.distance( limb.place( 3 ), { 2, 0, 0 } ), 0.0f, 1.0e-4f );
	// carried somewhere (a jump, not a swing): it starts again from there
	limb.graph.nodes[1].transform.position = { 0, 80, 0 };
	uf::graph::updateAnimation( limb.graph, 1.0f / 60.0f );
	EXPECT_NEAR( limb.distance( limb.place( 3 ), { 2, 80, 0 } ), 0.0f, 1.0e-3f );
})

TEST(GraphRig_AColliderOnANodeKeepsASpringBonesTipOutOfIt, {
	// the tip of a bone that sags 0.4 under its gravity, over a ball that is in the way
	auto sag = [&]( bool ball ) {
		Limb limb;
		jiggle( limb, 40.0f );
		if ( ball ) {
			auto& collider = limb.graph.metadata["colliders"][0];
			collider["name"] = "ball"; collider["node"] = 0; collider["shape"] = "sphere"; collider["radius"] = 0.3f;
			collider["offset"][0] = 2.0f; collider["offset"][1] = -0.5f; collider["offset"][2] = 0.0f;
			limb.graph.metadata["springs"][0]["colliders"][0] = "ball";
			uf::graph::metadataChanged( limb.graph );
		}
		for ( int i = 0; i < 60 * 8; ++i ) uf::graph::updateAnimation( limb.graph, 1.0f / 60.0f );
		return limb.place( 3 ).y;
	};
	const float free = sag( false ), held = sag( true );
	EXPECT_NEAR( free, -0.4f / std::sqrt( 1.16f ), 5.0e-3f ); // (the tip is 0.4 below where it was, a unit along: the node is a unit from the bone toward it)
	EXPECT_GT( held, free + 0.1f ); // (the ball holds the tip up: its top is at -0.2)
	EXPECT_GE( held, -0.25f );
})

// a ragdoll's limb pinned to a place: the arm is three bodies joined by ball and sockets, one for each of the limb's joints, and the hand is held where it is told
TEST(GraphRig_ARagdollsHandIsPinnedAndDragsTheRest, {
	Limb limb;
	limb.arm();
	pod::World world;
	world.gravity = { 0, -9.81f, 0 };
	uf::Object objects[3];
	pod::PhysicsBody* bodies[3] = {};
	for ( int i = 0; i < 3; ++i ) {
		bodies[i] = &uf::physics::create( world, objects[i], 1.0f, pod::Vector3f{} );
		uf::physics::initialize( *bodies[i], pod::OBB{ .center = {}, .extent = { 0.1f, 0.1f, 0.1f } } );
		bodies[i]->transform->position = { (float) i, 0, 0 };
		bodies[i]->linearDamping = 0.6f; bodies[i]->angularDamping = 0.6f; // (so it comes to rest: a chain with nothing to take its energy swings for ever)
		limb.graph.nodes[i + 1].entity = &objects[i];
	}
	for ( int i = 1; i < 3; ++i ) {
		auto& joint = uf::physics::constrain( *bodies[i - 1], *bodies[i] );
		uf::physics::constrainBallSocket( joint, pod::Vector3f{ i - 0.5f, 0, 0 } );
	}
	EXPECT_FALSE( uf::graph::ragdollPin( limb.graph, "nothing", { 0, 0, 0 } ) ); // (no such chain)
	EXPECT_TRUE( uf::graph::ragdollPin( limb.graph, "arm", { 2.0f, 2.0f, 0.0f }, 8.0f ) );
	for ( int i = 0; i < 240; ++i ) uf::physics::substep( world, 1.0f / 60.0f, uf::physics::settings.substeps );
	EXPECT_NEAR( bodies[2]->transform->position.y, 2.0f, 0.1f ); // (the hand is where it was sent)
	EXPECT_GT( bodies[0]->transform->position.y, -0.5f ); // (and the rest hangs from it, in a place where it is held: not fallen to where they would be)
	EXPECT_TRUE( uf::physics::findPin( *bodies[2] ) != NULL );
	EXPECT_TRUE( uf::graph::ragdollRelease( limb.graph, "arm" ) );
	EXPECT_TRUE( uf::physics::findPin( *bodies[2] ) == NULL );
	for ( int i = 0; i < 3; ++i ) { limb.graph.nodes[i + 1].entity = NULL; uf::physics::destroy( objects[i] ); }
})

// feet on uneven ground: a leg hanging from a hip a metre up (the body is the model's node, the hip its child), over a floor in a physics world of its own
namespace {
	struct Leg : Limb {
		pod::World world;
		uf::Object floorObject, stepObject;
		Leg() {
			graph.nodes[1].name = "hip"; graph.nodes[2].name = "knee"; graph.nodes[3].name = "foot";
			graph.nodes[1].transform.position = { 0, 1, 0 };
			graph.nodes[2].transform.position = { 0, -0.5f, 0 };
			graph.nodes[3].transform.position = { 0, -0.5f, 0 };
			auto& skin = storage.skins["skin"];
			for ( int32_t i = 1; i < 4; ++i ) skin.inverseBindMatrices[i - 1] = uf::matrix::inverse( uf::transform::model( graph.nodes[i].transform ) );
			graph.metadata["ik"][0]["name"] = "leg";
			graph.metadata["ik"][0]["joints"][0] = "hip"; graph.metadata["ik"][0]["joints"][1] = "knee"; graph.metadata["ik"][0]["joints"][2] = "foot";
			graph.metadata["ik"][0]["pole"][0] = 0.0f; graph.metadata["ik"][0]["pole"][1] = 0.0f; graph.metadata["ik"][0]["pole"][2] = 1.0f;
			graph.metadata["ik"][0]["sole"] = 0.0f;
			graph.metadata["rig"]["ground"]["feet"][0] = "leg";
			graph.metadata["rig"]["ground"]["probe"] = 1.0f;
			graph.metadata["rig"]["ground"]["margin"] = 0.2f;
			graph.metadata["rig"]["ground"]["rate"] = 1000.0f; // (the ground is followed at once: a test is not about how smoothly)
			uf::graph::metadataChanged( graph );
			world.gravity = { 0, -9.81f, 0 };
			graph.rig.ground.world = &world;
		}
		// a static block under the foot, its top at this height (and the world has its structures made)
		void ground( float top ) {
			auto& body = uf::physics::create( world, floorObject, 0.0f, pod::Vector3f{} );
			uf::physics::initialize( body, pod::OBB{ .center = {}, .extent = { 5, 5, 5 } } );
			body.transform->position = { 0, top - 5.0f, 0 };
			uf::physics::substep( world, 1.0f / 60.0f, 1 );
		}
		~Leg() { uf::physics::destroy( floorObject ); }
	};
}

TEST(GraphRig_AFootIsPutOnTheGroundUnderIt, {
	Leg leg;
	leg.ground( 0.25f ); // (a step a quarter of a metre up under a foot that is on the floor)
	uf::graph::updateAnimation( leg.graph, 1.0f / 60.0f );
	EXPECT_NEAR( leg.place( 3 ).y, 0.25f, 5.0e-3f );
	EXPECT_NEAR( leg.place( 3 ).x, 0.0f, 5.0e-3f );
	EXPECT_NEAR( leg.distance( leg.place( 1 ), leg.place( 2 ) ), 0.5f, 1.0e-3f ); // (the bones are as long as they were)
	// the knee is bent forward, as the pole says
	EXPECT_GT( leg.place( 2 ).z, 0.05f );
})

TEST(GraphRig_ABodyIsLoweredToTheFootThatGoesLowestSoTheLegCanReach, {
	Leg leg;
	leg.ground( -0.4f ); // (a pit: the floor is 0.4 below where the animation is, and the leg is a metre long with the hip a metre up)
	for ( int i = 0; i < 5; ++i ) uf::graph::updateAnimation( leg.graph, 1.0f / 60.0f );
	EXPECT_NEAR( leg.place( 3 ).y, -0.4f, 5.0e-3f ); // (the foot is on it)
	EXPECT_NEAR( leg.graph.nodes[0].transform.position.y, -0.4f, 5.0e-3f ); // (the body went down to it, which is what the leg reaches from)
})

TEST(GraphRig_AFootWithNoGroundUnderItIsLeftToTheAnimation, {
	Leg leg; // (no ground: the ray finds nothing)
	uf::physics::substep( leg.world, 1.0f / 60.0f, 1 );
	for ( int i = 0; i < 5; ++i ) uf::graph::updateAnimation( leg.graph, 1.0f / 60.0f );
	EXPECT_NEAR( leg.place( 3 ).y, 0.0f, 1.0e-4f );
	EXPECT_NEAR( leg.graph.nodes[0].transform.position.y, 0.0f, 1.0e-4f );
	EXPECT_FALSE( leg.graph.rig.chains[0].grounded );
})

TEST(GraphRig_AFootTheAnimationHasInTheAirIsLeftToIt, {
	Leg leg;
	leg.graph.nodes[1].transform.orientation = uf::quaternion::axisAngle( Vec{ 1, 0, 0 }, -1.0f ); // (the thigh swung forward: the foot is well off the floor)
	leg.ground( 0.25f );
	uf::graph::updateAnimation( leg.graph, 1.0f / 60.0f );
	const Vec swung = leg.place( 3 );
	EXPECT_GT( swung.y - 0.0f, 0.3f ); // (more than the margin up)
	EXPECT_FALSE( leg.graph.rig.chains[0].grounded );
	leg.graph.nodes[1].transform.orientation = { 0, 0, 0, 1 };
})

TEST(GraphRig_AFootFollowsTheGroundNotAllAtOnce, {
	Leg leg;
	leg.graph.metadata["rig"]["ground"]["rate"] = 6.0f; // (a tenth of a second or so)
	uf::graph::metadataChanged( leg.graph );
	leg.ground( 0.25f );
	uf::graph::updateAnimation( leg.graph, 1.0f / 60.0f );
	const float first = leg.place( 3 ).y;
	EXPECT_GT( first, 0.0f ); EXPECT_LT( first, 0.2f ); // (on its way)
	for ( int i = 0; i < 60; ++i ) uf::graph::updateAnimation( leg.graph, 1.0f / 60.0f );
	EXPECT_NEAR( leg.place( 3 ).y, 0.25f, 5.0e-3f );
})

// a foot lock: the animation says its foot is down from a quarter to three quarters of the cycle, and the entity goes along at its own pace: the foot is where it was put down for as long as that is
TEST(GraphRig_AFootTheAnimationHasDownStaysWhereItWasPutWhileTheEntityGoesOn, {
	Leg leg;
	leg.graph.nodes[1].transform.position = { 0, 1.2f, 0 }; leg.graph.nodes[2].transform.position = { 0, -0.6f, 0 }; leg.graph.nodes[3].transform.position = { 0, -0.6f, 0 }; // (a longer leg: it reaches while the hip goes on)
	auto& skin = leg.storage.skins["skin"];
	for ( int32_t i = 1; i < 4; ++i ) skin.inverseBindMatrices[i - 1] = uf::matrix::inverse( uf::transform::model( leg.graph.nodes[i].transform ) );
	leg.graph.metadata["rig"]["ground"]["lock"] = true;
	auto& rule = leg.graph.metadata["rig"]["rules"]["walk"][0];
	rule["chain"] = "leg"; rule["type"] = 3; rule["start"] = 0.1f; rule["peak"] = 0.3f; rule["tail"] = 0.7f; rule["end"] = 0.9f;
	uf::graph::metadataChanged( leg.graph );
	auto& animation = leg.storage.animations["walk"];
	animation.name = "walk"; animation.start = 0.0f; animation.end = 1.0f;
	leg.graph.animations.emplace_back( "walk" );
	leg.graph.sequence.emplace( "walk" );
	leg.graph.settings.animations.override.a = -std::numeric_limits<float>::max(); // (no blend in: it is the animation's pose from the start)
	uf::Object entity;
	auto& transform = entity.getComponent<pod::Transform<>>();
	leg.graph.root.entity = &entity;

	const float dt = 1.0f / 60.0f, pace = 0.5f; // (the entity: half a metre a second, and the cycle is a second)
	float firstDown = NAN, worstDown = 0.0f, ahead = 0.0f;
	for ( int frame = 0; frame < 55; ++frame ) {
		transform.position.z += pace * dt;
		uf::graph::updateAnimation( leg.graph, dt );
		const float phase = leg.storage.animations["walk"].cur;
		const float world = transform.position.z + leg.place( 3 ).z;
		if ( phase > 0.35f && phase < 0.65f ) {
			if ( std::isnan( firstDown ) ) firstDown = world;
			worstDown = std::max( worstDown, std::fabs( world - firstDown ) );
		}
		if ( phase > 0.0f && phase < 0.08f ) ahead = world - transform.position.z; // (before it is down, it goes with the entity)
	}
	EXPECT_FALSE( std::isnan( firstDown ) );
	EXPECT_LT( worstDown, 2.0e-3f ); // (down: it did not move in the world while the hip went 0.15 m)
	EXPECT_NEAR( ahead, 0.0f, 2.0e-3f );
	// and afterwards it is back with the entity (the rule has let go)
	for ( int frame = 0; frame < 20; ++frame ) { transform.position.z += pace * dt; uf::graph::updateAnimation( leg.graph, dt ); }
	EXPECT_NEAR( leg.place( 3 ).z, 0.0f, 2.0e-3f );
	leg.graph.root.entity = NULL;
})

TEST(GraphRig_AFootGoesWithTheEntityWhenLockIsNotAskedFor, {
	Leg leg; // (no `lock`)
	leg.graph.nodes[1].transform.position = { 0, 1.2f, 0 }; leg.graph.nodes[2].transform.position = { 0, -0.6f, 0 }; leg.graph.nodes[3].transform.position = { 0, -0.6f, 0 };
	auto& rule = leg.graph.metadata["rig"]["rules"]["walk"][0];
	rule["chain"] = "leg"; rule["type"] = 3; rule["start"] = 0.1f; rule["peak"] = 0.3f; rule["tail"] = 0.7f; rule["end"] = 0.9f;
	uf::graph::metadataChanged( leg.graph );
	auto& animation = leg.storage.animations["walk"];
	animation.name = "walk"; animation.end = 1.0f;
	leg.graph.sequence.emplace( "walk" );
	leg.graph.settings.animations.override.a = -std::numeric_limits<float>::max();
	uf::Object entity;
	leg.graph.root.entity = &entity;
	for ( int frame = 0; frame < 30; ++frame ) { entity.getComponent<pod::Transform<>>().position.z += 0.5f / 60.0f; uf::graph::updateAnimation( leg.graph, 1.0f / 60.0f ); }
	EXPECT_NEAR( leg.place( 3 ).z, 0.0f, 1.0e-3f ); // (in the graph's own space the foot is where the animation has it)
	leg.graph.root.entity = NULL;
})
