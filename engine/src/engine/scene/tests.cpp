// The scheduler's awake list: entities whose behaviors all sleep are parked and not visited, and a wake() puts them back in the order the ticks run (`test Awake`)
#include <uf/engine/scene/awake.h>
#include <uf/engine/object/object.h>
#include <uf/utils/tests/tests.h>

namespace {
	typedef uf::stl::vector<uint32_t> Entries;
	uf::stl::vector<const uf::Component::WakeToken*> tokensOf( uf::Object& a, uf::Object& b, uf::Object& c ) {
		return { a.wakeBlock(), b.wakeBlock(), c.wakeBlock() };
	}
	bool sleepingAt0( uf::Object& o ) { return o.sleeping( 0 ); }
}

TEST(Awake_AParkedEntityIsNotVisitedUntilItIsWoken, {
	uf::scene::Awake awake; // (declared first: it outlives the entities it parks)
	uf::Object a, b, c;
	awake.reset( tokensOf( a, b, c ) );
	EXPECT_TRUE( awake.entries() == (Entries{ 0, 1, 2 } ) );

	a.sleepAt( 0, a.wakeToken() ); c.sleepAt( 0, c.wakeToken() ); // a and c have nothing to do, b does
	uf::Object* objects[] = { &a, &b, &c };
	awake.park( [&]( size_t i ){ return sleepingAt0( *objects[i] ); } );
	EXPECT_TRUE( awake.entries() == (Entries{ 1 } ) );

	awake.drain();
	EXPECT_TRUE( awake.entries() == (Entries{ 1 } ) ); // nothing was woken

	c.wake(); // woken out of order: the list stays in the order the ticks run
	awake.drain();
	EXPECT_TRUE( awake.entries() == (Entries{ 1, 2 } ) );
	a.wake();
	awake.drain();
	EXPECT_TRUE( awake.entries() == (Entries{ 0, 1, 2 } ) );
})

TEST(Awake_WakingAnEntityThatIsNotParkedQueuesNothing, {
	uf::scene::Awake awake;
	uf::Object a, b, c;
	awake.reset( tokensOf( a, b, c ) );
	b.wake(); b.wake();
	awake.drain();
	EXPECT_TRUE( awake.entries() == (Entries{ 0, 1, 2 } ) );
})

TEST(Awake_AnEntityWokenTwiceWhileParkedIsListedOnce, {
	uf::scene::Awake awake;
	uf::Object a, b, c;
	awake.reset( tokensOf( a, b, c ) );
	b.sleepAt( 0, b.wakeToken() );
	uf::Object* objects[] = { &a, &b, &c };
	awake.park( [&]( size_t i ){ return sleepingAt0( *objects[i] ); } );
	EXPECT_TRUE( awake.entries() == (Entries{ 0, 2 } ) );
	b.wake(); b.wake(); b.wake();
	awake.drain();
	EXPECT_TRUE( awake.entries() == (Entries{ 0, 1, 2 } ) );
})

// the wake that lands between the check that found the entity asleep and the park would not be seen by the wake() (it is not parked yet) and not by the check either
TEST(Awake_AWakeBetweenTheCheckAndTheParkKeepsTheEntityOnTheList, {
	uf::scene::Awake awake;
	uf::Object a, b, c;
	awake.reset( tokensOf( a, b, c ) );
	a.sleepAt( 0, a.wakeToken() );
	uf::Object* objects[] = { &a, &b, &c };
	bool woke = false;
	awake.park( [&]( size_t i ){
		bool asleep = sleepingAt0( *objects[i] );
		if ( i == 0 && asleep && !woke ) { woke = true; a.wake(); } // (after the first look, before the park)
		return asleep;
	} );
	EXPECT_TRUE( woke );
	EXPECT_TRUE( awake.entries() == (Entries{ 0, 1, 2 } ) );
	EXPECT_TRUE( a.wakeBlock()->parkedIn.load() == NULL );
	awake.drain();
	EXPECT_TRUE( awake.entries() == (Entries{ 0, 1, 2 } ) );
})

TEST(Awake_AnEntityDestroyedWhileParkedLeavesTheQueue, {
	uf::scene::Awake awake;
	uf::Object a, c;
	{
		uf::Object b;
		awake.reset( tokensOf( a, b, c ) );
		b.sleepAt( 0, b.wakeToken() );
		uf::Object* objects[] = { &a, &b, &c };
		awake.park( [&]( size_t i ){ return sleepingAt0( *objects[i] ); } );
		b.wake(); // queued...
	} // ...and gone before the scheduler looks
	awake.drain();
	EXPECT_TRUE( awake.entries() == (Entries{ 0, 2 } ) );
})

TEST(Awake_StartingOverForgetsTheOldList, {
	uf::scene::Awake awake;
	uf::Object a, b, c;
	awake.reset( tokensOf( a, b, c ) );
	a.sleepAt( 0, a.wakeToken() );
	uf::Object* objects[] = { &a, &b, &c };
	awake.park( [&]( size_t i ){ return sleepingAt0( *objects[i] ); } );
	a.wake(); // queued under the old list
	awake.reset( tokensOf( c, b, a ) ); // the entities come in another order now, all awake
	EXPECT_TRUE( awake.entries() == (Entries{ 0, 1, 2 } ) );
	EXPECT_TRUE( a.wakeBlock()->parkedIn.load() == NULL );
	awake.drain();
	EXPECT_TRUE( awake.entries() == (Entries{ 0, 1, 2 } ) );
})
