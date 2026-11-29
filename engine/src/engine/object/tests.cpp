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
	o.queueHook( "test:Wake.Nothing", 0.0f );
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
	emitter.emit( "test:Wake.Source", &clip );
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
	o.queueHook( "test:ObjectIdle.Hook", -1.0f );
	EXPECT_FALSE( o.sleeping( uf::scene::SLEEP_OBJECT ) );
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
	EXPECT_TRUE( o.wakeBlock()->timer.load() != 0 ); // ...when it is woken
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

// a hook queued by hashed name was unimplemented behind a misspelled macro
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
	uf::Object o;
	auto& metadata = o.getComponent<uf::ObjectBehavior::Metadata>();
	o.addHook( "test:ObjectIdle.Mid", [&]{ o.wake(); } );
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
	metadata.system.hotReload.mtime = ~(size_t) 0; // nothing to reload
	uf::ObjectBehavior::tick( o );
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
	uf::Component::wakeDue( 200.0 ); // once
	EXPECT_EQ( o.wakeToken(), token );
})

TEST(Wake_OnlyTheEarliestTimedWakeIsKept, {
	uf::Object o;
	o.wakeAt( 100.0 );
	auto pending = o.wakeBlock()->timer.load();
	o.wakeAt( 300.0 );
	EXPECT_EQ( o.wakeBlock()->timer.load(), pending );
	o.wakeAt( 50.0 ); // earlier: it is the one that counts
	EXPECT_TRUE( o.wakeBlock()->timer.load() < pending );
	auto token = o.wakeToken();
	uf::Component::wakeDue( 60.0 );
	EXPECT_TRUE( o.wakeToken() != token );
	uf::Component::wakeDue( 1000.0 );
})

TEST(Wake_AnEntityDestroyedWithATimedWakeTakesItWithIt, {
	uf::Object bystander;
	auto token = bystander.wakeToken();
	{
		uf::Object o;
		o.wakeAt( 100.0 );
	}
	uf::Component::wakeDue( 1000.0 );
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
