// Entity uids: the uid -> entity index, and the (pointer, uid) check for a pointer that may have outlived its entity (run them with `test Entity`)
#include <uf/engine/entity/entity.h>
#include <uf/engine/object/object.h>
#include <uf/utils/tests/tests.h>

TEST(Entity_UidIndexFindsLiveEntities, {
	uf::Object a, b;
	EXPECT_TRUE( uf::Entity::find( 0 ) == NULL );
	a.setUid(); b.setUid();
	EXPECT_TRUE( a.getUid() != 0 );
	EXPECT_TRUE( a.getUid() != b.getUid() );
	EXPECT_TRUE( uf::Entity::find( a.getUid() ) == &a );
	EXPECT_TRUE( uf::Entity::find( b.getUid() ) == &b );
	EXPECT_TRUE( uf::Entity::globalFindByUid( a.getUid() ) == &a );
	EXPECT_TRUE( uf::Entity::alive( &a, a.getUid() ) );
	EXPECT_FALSE( uf::Entity::alive( &a, b.getUid() ) ); // the right uid for another entity is not this one
	EXPECT_FALSE( uf::Entity::alive( &a, 0 ) );
	EXPECT_FALSE( uf::Entity::alive( NULL, a.getUid() ) );
	a.unsetUid(); b.unsetUid();
})

TEST(Entity_UidIsGoneWithItsEntity, {
	uf::Object a;
	a.setUid();
	auto uid = a.getUid();
	auto* pointer = &a;
	a.unsetUid();
	EXPECT_EQ( a.getUid(), 0 );
	EXPECT_TRUE( uf::Entity::find( uid ) == NULL );
	EXPECT_FALSE( uf::Entity::alive( pointer, uid ) );
	// a new entity never takes the old uid, so a stale (pointer, uid) pair cannot match whatever lives at that address next
	a.setUid();
	EXPECT_TRUE( a.getUid() != uid );
	EXPECT_FALSE( uf::Entity::alive( pointer, uid ) );
	EXPECT_TRUE( uf::Entity::alive( pointer, a.getUid() ) );
	a.unsetUid();
})

TEST(Entity_SettingAUidTwiceDoesNotLeaveTheOldOne, {
	uf::Object a;
	a.setUid();
	auto first = a.getUid();
	a.setUid();
	EXPECT_TRUE( uf::Entity::find( first ) == NULL );
	EXPECT_TRUE( uf::Entity::find( a.getUid() ) == &a );
	a.unsetUid();
	a.unsetUid(); // twice is fine
})

TEST(Entity_ResolveFollowsTheUidNotTheDanglingPointer, {
	pod::Resolvable<uf::Object> resolvable;
	{
		uf::Object a;
		a.setUid();
		resolvable = a.resolvable<uf::Object>();
		EXPECT_TRUE( &uf::Entity::resolve( resolvable ) == &a );
	}
	// `a` is destroyed and its pointer dangles: the uid says it is gone, so it resolves to the null entity instead of reading the pointer
	EXPECT_TRUE( &uf::Entity::resolve( resolvable ) == &uf::Entity::null.as<uf::Object>() );
	// no uid to go by (never initialized): the pointer is all there is
	uf::Object b;
	auto bare = b.resolvable<uf::Object>();
	EXPECT_TRUE( &uf::Entity::resolve( bare ) == &b );
})
