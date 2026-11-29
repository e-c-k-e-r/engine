// The wake surface: an entity's wake token, and ObjectBehavior::tick going to sleep at it. The scene skips a sleeping tick until the entity is woken (`test Wake`, `test ObjectIdle`)
#include <uf/engine/object/object.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/scene/awake.h>
#include <uf/utils/component/component.h>
#include <uf/utils/audio/audio.h>
#include <uf/utils/audio/emitter.h>
#include <uf/utils/hook/hook.h>
#include <uf/utils/tests/tests.h>

namespace {
	struct IdleProbe { int value = 0; };
}

TEST(Wake_EverythingThatShouldWakeAnEntityChangesItsToken, {
	uf::Object o;
	auto token = o.wakeToken();
	o.wake();
	EXPECT_TRUE( o.wakeToken() != token );
	token = o.wakeToken();
	o.addComponent<IdleProbe>(); // a component set that changes
	EXPECT_TRUE( o.wakeToken() != token );
	token = o.wakeToken();
	o.deleteComponent<IdleProbe>();
	EXPECT_TRUE( o.wakeToken() != token );
	token = o.wakeToken();
	o.queueHook( "test:Wake.Nothing", 0.0f ); // (nothing is listening: it is the queueing that wakes)
	EXPECT_TRUE( o.wakeToken() != token );
})

TEST(Wake_TheTokenIsPerEntity, {
	uf::Object a, b;
	auto before = b.wakeToken();
	a.wake(); a.addComponent<IdleProbe>();
	EXPECT_EQ( b.wakeToken(), before );
})

TEST(Wake_AnEmitterIsEmptyUntilItHasASource, {
	uf::AudioEmitter emitter;
	EXPECT_TRUE( emitter.empty() );
	pod::AudioClip clip;
	emitter.emit( "test:Wake.Source", &clip ); // (a source with nothing behind it: what has to make the entity's behaviors look at it)
	EXPECT_FALSE( emitter.empty() );
	emitter.cleanup( true );
	EXPECT_TRUE( emitter.empty() );
})

TEST(ObjectIdle_AnEntityWithNothingToDoSleeps, {
	uf::Object o;
	auto& metadata = o.getComponent<uf::ObjectBehavior::Metadata>();
	uf::ObjectBehavior::tick( o );
	EXPECT_TRUE( o.sleeping( uf::scene::SLEEP_OBJECT ) );
})

TEST(ObjectIdle_AQueuedHookWakesItAndIsRunByTheNextTick, {
	uf::Object o;
	auto& metadata = o.getComponent<uf::ObjectBehavior::Metadata>();
	uf::ObjectBehavior::tick( o );
	EXPECT_TRUE( o.sleeping( uf::scene::SLEEP_OBJECT ) ); // asleep...
	int ran = 0;
	o.addHook( "test:ObjectIdle.Hook", [&]{ ++ran; } );
	o.queueHook( "test:ObjectIdle.Hook", -1.0f ); // (due: the tick runs what is strictly earlier than now, and the clock does not move in a test)
	EXPECT_FALSE( o.sleeping( uf::scene::SLEEP_OBJECT ) ); // ...and not any more: the scene calls the tick again
	uf::ObjectBehavior::tick( o );
	EXPECT_EQ( ran, 1 );
	EXPECT_TRUE( o.sleeping( uf::scene::SLEEP_OBJECT ) ); // run, the queue is empty again: asleep
})

TEST(ObjectIdle_ADelayedHookSleepsUntilItIsDue, {
	uf::Object o;
	auto& metadata = o.getComponent<uf::ObjectBehavior::Metadata>();
	int ran = 0;
	o.addHook( "test:ObjectIdle.Later", [&]{ ++ran; } );
	o.queueHook( "test:ObjectIdle.Later", 3600.0f ); // an hour from now
	uf::ObjectBehavior::tick( o );
	EXPECT_EQ( ran, 0 );
	EXPECT_TRUE( o.sleeping( uf::scene::SLEEP_OBJECT ) ); // nothing to do until then...
	EXPECT_TRUE( o.wakeBlock()->timer.load() != 0 );       // ...when it is woken
})

TEST(ObjectIdle_ADueHookIsNotSleptThrough, {
	uf::Object o;
	auto& metadata = o.getComponent<uf::ObjectBehavior::Metadata>();
	int ran = 0;
	o.addHook( "test:ObjectIdle.Due", [&]{ ++ran; } );
	o.queueHook( "test:ObjectIdle.Due", -1.0f );
	uf::ObjectBehavior::tick( o );
	EXPECT_EQ( ran, 1 );
	EXPECT_TRUE( o.sleeping( uf::scene::SLEEP_OBJECT ) ); // run, nothing left
})

// a hook queued by its hashed name (the key resolveHookKey gives) was "unimplemented" for as long as a misspelled macro kept the branch that runs it out
TEST(ObjectIdle_AHookQueuedByItsHashedNameRuns, {
	uf::Object o;
	auto& metadata = o.getComponent<uf::ObjectBehavior::Metadata>();
	int ran = 0;
	size_t key = o.formatHookName( "test:ObjectIdle.Hashed.%UID%" );
	o.addHook( key, [&]{ ++ran; } );
	o.queueHook( key, -1.0f );
	uf::ObjectBehavior::tick( o );
	EXPECT_EQ( ran, 1 );
})

TEST(ObjectIdle_ChangingItsComponentsWakesIt, {
	uf::Object o;
	auto& metadata = o.getComponent<uf::ObjectBehavior::Metadata>();
	uf::ObjectBehavior::tick( o );
	EXPECT_TRUE( o.sleeping( uf::scene::SLEEP_OBJECT ) );
	o.addComponent<IdleProbe>();
	EXPECT_FALSE( o.sleeping( uf::scene::SLEEP_OBJECT ) );
})

TEST(ObjectIdle_AWakeDuringTheTickIsNotSleptThrough, {
	// the tick reads the token when it starts: whatever wakes the entity after that makes the token differ from the one it sleeps at
	uf::Object o;
	auto& metadata = o.getComponent<uf::ObjectBehavior::Metadata>();
	o.addHook( "test:ObjectIdle.Mid", [&]{ o.wake(); } ); // (a hook that wakes its own entity, run by the tick)
	o.queueHook( "test:ObjectIdle.Mid", -1.0f );
	uf::ObjectBehavior::tick( o );
	EXPECT_FALSE( o.sleeping( uf::scene::SLEEP_OBJECT ) );
})

TEST(ObjectIdle_FollowingAParentNeverSleeps, {
	uf::Object o;
	auto& metadata = o.getComponent<uf::ObjectBehavior::Metadata>();
	metadata.transform.trackParent = true;
	uf::ObjectBehavior::tick( o );
	EXPECT_FALSE( o.sleeping( uf::scene::SLEEP_OBJECT ) );
})

TEST(ObjectIdle_HotReloadSleepsBetweenItsChecks, {
	uf::Object o;
	auto& metadata = o.getComponent<uf::ObjectBehavior::Metadata>();
	metadata.system.hotReload.enabled = true;
	metadata.system.hotReload.mtime = ~(size_t) 0; // (nothing to reload)
	uf::ObjectBehavior::tick( o ); // looks at the file now, and is not due to again for a while
	EXPECT_TRUE( o.sleeping( uf::scene::SLEEP_OBJECT ) );
	EXPECT_TRUE( o.wakeBlock()->timer.load() != 0 );
})

// ---- timed wakes (Component::wakeAt, wakeDue) ----
TEST(Wake_ATimedWakeComesWhenItsTimeDoes, {
	uf::Object o;
	auto token = o.wakeToken();
	o.wakeAt( 100.0 );
	uf::Component::wakeDue( 99.0 );
	EXPECT_EQ( o.wakeToken(), token );
	uf::Component::wakeDue( 100.5 );
	EXPECT_TRUE( o.wakeToken() != token );
	EXPECT_EQ( o.wakeBlock()->timer.load(), 0 );
	token = o.wakeToken();
	uf::Component::wakeDue( 200.0 ); // (once)
	EXPECT_EQ( o.wakeToken(), token );
})

TEST(Wake_OnlyTheEarliestTimedWakeIsKept, {
	uf::Object o;
	o.wakeAt( 100.0 );
	auto pending = o.wakeBlock()->timer.load();
	o.wakeAt( 300.0 ); // later than the one that is coming: not queued
	EXPECT_EQ( o.wakeBlock()->timer.load(), pending );
	o.wakeAt( 50.0 ); // earlier: it is the one that counts
	EXPECT_TRUE( o.wakeBlock()->timer.load() < pending );
	auto token = o.wakeToken();
	uf::Component::wakeDue( 60.0 );
	EXPECT_TRUE( o.wakeToken() != token );
	uf::Component::wakeDue( 1000.0 ); // (the 100 is still there and wakes it too: a behavior that finds it is not time yet asks again)
})

TEST(Wake_AnEntityDestroyedWithATimedWakeTakesItWithIt, {
	uf::Object bystander;
	auto token = bystander.wakeToken();
	{
		uf::Object o;
		o.wakeAt( 100.0 );
	}
	uf::Component::wakeDue( 1000.0 ); // nothing is left to wake (a stale pointer here is what ASAN is for)
	EXPECT_EQ( bystander.wakeToken(), token );
})

TEST(Wake_ATimedWakeOfAParkedEntityPutsItBackOnTheList, {
	uf::scene::Awake awake;
	uf::Object a, b;
	uf::stl::vector<const uf::Component::WakeToken*> tokens = { a.wakeBlock(), b.wakeBlock() };
	awake.reset( tokens );
	a.sleepAt( 0, a.wakeToken() );
	uf::Object* objects[] = { &a, &b };
	awake.park( [&]( size_t i ){ return objects[i]->sleeping( 0 ); } );
	EXPECT_EQ( awake.entries().size(), 1 );
	a.wakeAt( 10.0 );
	uf::Component::wakeDue( 11.0 );
	awake.drain();
	EXPECT_EQ( awake.entries().size(), 2 );
})
