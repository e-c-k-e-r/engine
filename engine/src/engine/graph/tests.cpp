// The per-frame answers the graph keeps from its metadata (`test GraphFlags`), and which graphs ObjectBehavior::tick has to keep ticking (`test GraphIdle`)
#include <uf/engine/graph/graph.h>
#include <uf/engine/object/object.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/tests/tests.h>

TEST(GraphFlags_AreReadFromTheMetadataOnceAndAgainWhenItIsToldItChanged, {
	pod::Graph graph;
	graph.metadata["renderer"]["skinned"] = true;
	graph.metadata["debug"]["draw"]["armature"] = true;
	EXPECT_TRUE( uf::graph::skinned( graph ) );
	EXPECT_TRUE( uf::graph::flags( graph ).drawArmature );

	// what the frame asks does not look at the metadata again...
	graph.metadata["renderer"]["skinned"] = false;
	EXPECT_TRUE( uf::graph::skinned( graph ) );
	// ...until whoever changed it says so
	uf::graph::metadataChanged( graph );
	EXPECT_FALSE( uf::graph::skinned( graph ) );
	EXPECT_TRUE( uf::graph::flags( graph ).drawArmature );
})

TEST(GraphFlags_AGraphWithNoMetadataIsNeitherSkinnedNorDrawn, {
	pod::Graph graph;
	EXPECT_FALSE( uf::graph::skinned( graph ) );
	EXPECT_FALSE( uf::graph::flags( graph ).drawArmature );
})

namespace {
	// a graph with a storage of its own (update() asks for it)
	struct GraphHolder {
		pod::Graph::Storage storage;
		pod::Graph graph;
		GraphHolder() { graph.storage = &storage; }
	};
}

namespace {
	// (a first tick makes the entity's metadata, which is a change of its components: the tests start from one that has it, as an entity that has been ticked before does)
	void settle( uf::Object& o ) { o.getComponent<uf::ObjectBehavior::Metadata>(); o.getComponent<pod::Transform<>>(); }
}

TEST(GraphIdle_AGraphThatIsNeitherAnimatedNorStreamedSleeps, {
	uf::Object o;
	GraphHolder holder;
	o.addComponent<pod::Graph>( holder.graph );
	settle( o );
	uf::ObjectBehavior::tick( o );
	EXPECT_TRUE( o.sleeping( uf::scene::SLEEP_OBJECT ) );
})

TEST(GraphIdle_ASkinnedOrStreamedGraphKeepsTicking, {
	{
		uf::Object o;
		GraphHolder holder;
		holder.graph.metadata["renderer"]["skinned"] = true;
		o.addComponent<pod::Graph>( holder.graph );
		settle( o );
		uf::ObjectBehavior::tick( o );
		EXPECT_FALSE( o.sleeping( uf::scene::SLEEP_OBJECT ) );
	}
	{
		uf::Object o;
		GraphHolder holder;
		holder.graph.settings.stream.enabled = true;
		o.addComponent<pod::Graph>( holder.graph );
		settle( o );
		uf::ObjectBehavior::tick( o );
		EXPECT_FALSE( o.sleeping( uf::scene::SLEEP_OBJECT ) );
	}
})

TEST(GraphIdle_ReallocatedBuffersKeepAGraphAwakeUntilTheyAreBound, {
	uf::Object o;
	GraphHolder holder;
	o.addComponent<pod::Graph>( holder.graph );
	settle( o );
	auto& graph = o.getComponent<pod::Graph>();
	graph.storage->shouldRebind = true; // (what the graph tick found after a buffer was reallocated)
	uf::ObjectBehavior::tick( o );
	EXPECT_FALSE( o.sleeping( uf::scene::SLEEP_OBJECT ) );
	graph.storage->shouldRebind = false;
	uf::ObjectBehavior::tick( o );
	EXPECT_TRUE( o.sleeping( uf::scene::SLEEP_OBJECT ) );
})
