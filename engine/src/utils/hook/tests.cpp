// Hook dispatch: hooks that add or remove hooks while they run, and dispatch racing registration from other threads (run them with `test Hooks`; ASAN / TSAN are the point)
#include <uf/utils/hook/hook.h>
#include <uf/engine/object/object.h>
#include <uf/utils/tests/tests.h>

#include <atomic>
#include <thread>

TEST(Hooks_RunInRegistrationOrder, {
	uf::stl::vector<int> order;
	auto a = uf::hooks.addHook( "test:Hooks.Order", [&]{ order.emplace_back( 1 ); } );
	auto b = uf::hooks.addHook( "test:Hooks.Order", [&]{ order.emplace_back( 2 ); } );
	auto c = uf::hooks.addHook( "test:Hooks.Order", [&]{ order.emplace_back( 3 ); } );
	auto results = uf::hooks.call( "test:Hooks.Order" );
	EXPECT_EQ( results.size(), 3 );
	EXPECT_EQ( order.size(), 3 );
	if ( order.size() == 3 ) { EXPECT_EQ( order[0], 1 ); EXPECT_EQ( order[1], 2 ); EXPECT_EQ( order[2], 3 ); }
	uf::hooks.removeHook( "test:Hooks.Order", a ); uf::hooks.removeHook( "test:Hooks.Order", b ); uf::hooks.removeHook( "test:Hooks.Order", c );
})

// the vector a dispatch walks used to be the one addHook() appended to (it reallocated under the walk)
TEST(Hooks_AddDuringCall, {
	int first = 0, second = 0;
	size_t added = 0;
	auto a = uf::hooks.addHook( "test:Hooks.Add", [&]{ ++first; if ( !added ) added = uf::hooks.addHook( "test:Hooks.Add", [&]{ ++second; } ); } );
	uf::hooks.call( "test:Hooks.Add" );
	EXPECT_EQ( first, 1 );
	EXPECT_EQ( second, 0 ); // a hook added by a running dispatch waits for the next call
	uf::hooks.call( "test:Hooks.Add" );
	EXPECT_EQ( first, 2 );
	EXPECT_EQ( second, 1 );
	uf::hooks.removeHook( "test:Hooks.Add", a ); uf::hooks.removeHook( "test:Hooks.Add", added );
})

TEST(Hooks_RemoveDuringCall, {
	int ranA = 0, ranB = 0, ranC = 0;
	size_t b = 0;
	auto a = uf::hooks.addHook( "test:Hooks.Remove", [&]{ ++ranA; uf::hooks.removeHook( "test:Hooks.Remove", b ); } );
	b = uf::hooks.addHook( "test:Hooks.Remove", [&]{ ++ranB; } );
	auto c = uf::hooks.addHook( "test:Hooks.Remove", [&]{ ++ranC; } );
	uf::hooks.call( "test:Hooks.Remove" );
	EXPECT_EQ( ranA, 1 );
	EXPECT_EQ( ranB, 0 ); // removed before its turn in the same dispatch
	EXPECT_EQ( ranC, 1 );
	uf::hooks.call( "test:Hooks.Remove" );
	EXPECT_EQ( ranB, 0 );
	EXPECT_EQ( ranC, 2 );
	uf::hooks.removeHook( "test:Hooks.Remove", a ); uf::hooks.removeHook( "test:Hooks.Remove", c );
})

TEST(Hooks_RemoveSelfDuringCall, {
	int ran = 0;
	size_t self = 0;
	self = uf::hooks.addHook( "test:Hooks.Self", [&]{ ++ran; uf::hooks.removeHook( "test:Hooks.Self", self ); } );
	uf::hooks.call( "test:Hooks.Self" );
	uf::hooks.call( "test:Hooks.Self" );
	EXPECT_EQ( ran, 1 );
	EXPECT_FALSE( uf::hooks.exists( "test:Hooks.Self" ) );
})

TEST(Hooks_NamesGoWhenTheirLastHookDoes, {
	EXPECT_FALSE( uf::hooks.exists( "test:Hooks.Names" ) );
	uf::hooks.removeHook( "test:Hooks.Names", 123456789 ); // unknown name / uid: nothing is created
	EXPECT_FALSE( uf::hooks.exists( "test:Hooks.Names" ) );
	auto a = uf::hooks.addHook( "test:Hooks.Names", []{} );
	auto b = uf::hooks.addHook( "test:Hooks.Names", []{} );
	EXPECT_TRUE( uf::hooks.exists( "test:Hooks.Names" ) );
	uf::hooks.removeHook( "test:Hooks.Names", a );
	EXPECT_TRUE( uf::hooks.exists( "test:Hooks.Names" ) );
	uf::hooks.removeHook( "test:Hooks.Names", b );
	EXPECT_FALSE( uf::hooks.exists( "test:Hooks.Names" ) );
	EXPECT_EQ( uf::hooks.call( "test:Hooks.Names" ).size(), 0 );
})

TEST(Hooks_CallFromInsideAHook, {
	int inner = 0, outer = 0;
	auto a = uf::hooks.addHook( "test:Hooks.Inner", [&]{ ++inner; } );
	auto b = uf::hooks.addHook( "test:Hooks.Outer", [&]{ ++outer; uf::hooks.call( "test:Hooks.Inner" ); } );
	uf::hooks.call( "test:Hooks.Outer" );
	EXPECT_EQ( outer, 1 );
	EXPECT_EQ( inner, 1 );
	uf::hooks.removeHook( "test:Hooks.Inner", a ); uf::hooks.removeHook( "test:Hooks.Outer", b );
})

// the asset thread dispatches while the main thread adds and removes (no locking at all before)
TEST(Hooks_DispatchWhileOtherThreadsRegister, {
	std::atomic<int> permanentRuns{ 0 };
	auto permanent = uf::hooks.addHook( "test:Hooks.Threads", [&]{ ++permanentRuns; } );
	const int calls = 3000, iterations = 1000;
	std::atomic<bool> go{ false };
	std::thread caller( [&]{ while ( !go ) std::this_thread::yield(); for ( int i = 0; i < calls; ++i ) uf::hooks.call( "test:Hooks.Threads" ); } );
	uf::stl::vector<std::thread> churn;
	for ( int t = 0; t < 3; ++t ) churn.emplace_back( [&]{
		while ( !go ) std::this_thread::yield();
		for ( int i = 0; i < iterations; ++i ) {
			auto uid = uf::hooks.addHook( "test:Hooks.Threads", []{} );
			uf::hooks.call( "test:Hooks.Threads" );
			uf::hooks.removeHook( "test:Hooks.Threads", uid );
		}
	});
	go = true;
	caller.join();
	for ( auto& thread : churn ) thread.join();
	EXPECT_GE( permanentRuns.load(), calls ); // the churners call too
	uf::hooks.removeHook( "test:Hooks.Threads", permanent );
	EXPECT_FALSE( uf::hooks.exists( "test:Hooks.Threads" ) );
})

// the name of a hook on an entity is the hash of its name and uid; it used to format the uid into a string for that, and has to stay the same number
TEST(Hooks_EntityHookNamesAreTheSameHashAsBefore, {
	const size_t uids[] = { 0, 1, 9, 10, 99, 100, 123456789, 4294967295ull, 18446744073709551615ull };
	for ( size_t uid : uids ) {
		uf::hashed_string base{ uf::stl::string_view( "test:Hooks.Name." ) };
		size_t before = uf::algo::fnv1a( FMT_FORMAT( "{}", uid ), base );
		EXPECT_EQ( (size_t) uf::Object::formatHookName( "test:Hooks.Name.%UID%", uid, false ), before );
	}
})
