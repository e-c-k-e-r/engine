// The numbers of a record (`test Record`)
#include <uf/engine/record/record.h>
#include <uf/utils/tests/tests.h>

#include <cmath>
#include <limits>

namespace {
	// largest component difference between two orientations, q and -q are the same rotation
	float apart( const pod::Quaternion<float>& a, const pod::Quaternion<float>& b ) {
		const float dot = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
		const float sign = dot < 0.0f ? -1.0f : 1.0f;
		return std::max( std::max( std::fabs( a.x - sign * b.x ), std::fabs( a.y - sign * b.y ) ), std::max( std::fabs( a.z - sign * b.z ), std::fabs( a.w - sign * b.w ) ) );
	}
	pod::Quaternion<float> unit( float x, float y, float z, float w ) {
		const float length = std::sqrt( x * x + y * y + z * z + w * w );
		return pod::Quaternion<float>{ x / length, y / length, z / length, w / length };
	}
}

TEST(Record_TheIntegersOfAWriterAreReadBackAtTheirEdges, {
	uf::record::Writer writer;
	const uint64_t unsigned_[] = { 0, 1, 127, 128, 16383, 16384, 0xFFFFFFFFull, 0x100000000ull, std::numeric_limits<uint64_t>::max() };
	const int64_t signed_[] = { 0, 1, -1, 63, -64, 64, -65, std::numeric_limits<int64_t>::max(), std::numeric_limits<int64_t>::min() };
	for ( auto v : unsigned_ ) writer.varint( v );
	for ( auto v : signed_ ) writer.zigzag( v );
	writer.u8( 200 ); writer.u16( 51000 ); writer.u32( 4000000000u ); writer.u64( 0x0123456789ABCDEFull );

	uf::record::Reader reader( writer.data() );
	for ( auto v : unsigned_ ) EXPECT_TRUE( reader.varint() == v );
	for ( auto v : signed_ ) EXPECT_TRUE( reader.zigzag() == v );
	EXPECT_EQ( int( reader.u8() ), 200 ); EXPECT_EQ( int( reader.u16() ), 51000 ); EXPECT_TRUE( reader.u32() == 4000000000u ); EXPECT_TRUE( reader.u64() == 0x0123456789ABCDEFull );
	EXPECT_TRUE( reader.ok() ); EXPECT_EQ( reader.remaining(), size_t(0) );
	uf::record::Writer small; small.varint( 100 ); small.zigzag( -3 ); small.zigzag( 5 );
	EXPECT_EQ( small.size(), size_t(3) );
})

TEST(Record_FloatsStringsAndPositionsAreReadBackAsTheyWere, {
	uf::record::Writer writer;
	writer.f32( 1.5f ); writer.f32( -0.0f ); writer.f64( 3.141592653589793 ); writer.string( "door_12" ); writer.string( "" ); writer.vec3( { 1.0f, -2.5f, 1.0e-6f } );
	writer.quantized( 0.5f, 1.0f / 128 ); writer.quantized( -0.01f, 1.0f / 128 ); writer.quantized( 0.0f, 1.0f / 128 );
	uf::record::Reader reader( writer.data() );
	EXPECT_NEAR( reader.f32(), 1.5f, 0.0f ); EXPECT_TRUE( std::signbit( reader.f32() ) ); EXPECT_TRUE( reader.f64() == 3.141592653589793 );
	EXPECT_EQ( reader.string(), uf::stl::string( "door_12" ) ); EXPECT_EQ( reader.string(), uf::stl::string( "" ) );
	const auto p = reader.vec3(); EXPECT_TRUE( p.x == 1.0f && p.y == -2.5f && p.z == 1.0e-6f );
	EXPECT_NEAR( reader.quantized( 1.0f / 128 ), 0.5f, 1.0f / 256 ); EXPECT_NEAR( reader.quantized( 1.0f / 128 ), -0.01f, 1.0f / 256 ); EXPECT_NEAR( reader.quantized( 1.0f / 128 ), 0.0f, 0.0f );
	EXPECT_TRUE( reader.ok() );
	uf::record::Writer rest; rest.quantized( 0.001f, 1.0f / 128 );
	EXPECT_EQ( rest.size(), size_t(1) );
})

TEST(Record_AReaderThatRunsPastTheEndIsNotOkAndReadsZerosAfterIt, {
	uf::record::Writer writer; writer.u16( 7 ); writer.varint( 300 );
	uf::record::Reader reader( writer.data() );
	EXPECT_EQ( int( reader.u16() ), 7 ); EXPECT_TRUE( reader.ok() );
	EXPECT_TRUE( reader.u64() == 0 ); // not enough left
	EXPECT_FALSE( reader.ok() );
	EXPECT_TRUE( reader.varint() == 0 && reader.u32() == 0 && reader.f32() == 0.0f && reader.string().empty() ); // and stays so
	EXPECT_FALSE( reader.ok() );
	// a string that says it is longer than what there is, and a varint that does not end
	uf::record::Writer lying; lying.varint( 1000 ); lying.u8( 1 );
	uf::record::Reader liar( lying.data() ); EXPECT_TRUE( liar.string().empty() ); EXPECT_FALSE( liar.ok() );
	const uint8_t endless[12] = { 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x01 };
	uf::record::Reader unending( endless, sizeof(endless) ); unending.varint(); EXPECT_FALSE( unending.ok() );
	uf::record::Reader nothing; EXPECT_TRUE( nothing.u8() == 0 ); EXPECT_FALSE( nothing.ok() );
})

TEST(Record_AnOrientationIsSixBytesAndComesBackWithinAThousandthOfAComponent, {
	// the axes, the half turns, one with the largest component negative, and a spread of the rest
	uf::stl::vector<pod::Quaternion<float>> cases = {
		{ 0, 0, 0, 1 }, { 0, 0, 0, -1 }, { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, unit( 1, 1, 1, 1 ), unit( -1, 1, -1, 1 ), unit( 0.1f, -0.9f, 0.2f, -0.3f ), unit( 0.5f, 0.5f, 0.5f, -0.5f ), unit( 0.0f, 0.7071f, 0.0f, 0.7071f ) };
	for ( int i = 0; i < 300; ++i ) cases.push_back( unit( std::sin( i * 1.3f ), std::cos( i * 2.1f ), std::sin( i * 0.7f + 1.0f ), std::cos( i * 0.31f ) ) );
	float worst = 0.0f;
	for ( auto& q : cases ) {
		uf::record::Writer writer; writer.quat( q );
		EXPECT_EQ( writer.size(), size_t(6) );
		uf::record::Reader reader( writer.data() );
		const auto back = reader.quat();
		EXPECT_TRUE( reader.ok() );
		worst = std::max( worst, apart( q, back ) );
		const float length = std::sqrt( back.x * back.x + back.y * back.y + back.z * back.z + back.w * back.w );
		EXPECT_NEAR( length, 1.0f, 2.0e-4f );
	}
	EXPECT_TRUE( worst < 1.0e-3f );
	// q and -q are one rotation, and are said as one
	uf::record::Writer a, b; a.quat( unit( 0.2f, 0.4f, -0.6f, 0.3f ) ); b.quat( unit( -0.2f, -0.4f, 0.6f, -0.3f ) );
	EXPECT_TRUE( a.data() == b.data() );
	uf::record::Writer big; big.quat( pod::Quaternion<float>{ 0, 0, 0, 5 } ); uf::record::Reader bigger( big.data() ); EXPECT_NEAR( bigger.quat().w, 1.0f, 1.0e-6f );
	uf::record::Writer none; none.quat( pod::Quaternion<float>{ 0, 0, 0, 0 } ); uf::record::Reader nothing( none.data() ); EXPECT_NEAR( nothing.quat().w, 1.0f, 1.0e-6f );
})

TEST(Record_AWindowIsASectionThatAReaderGoesPastWhateverIsReadOfIt, {
	uf::record::Writer writer;
	writer.u8( 1 ); writer.varint( 5 ); writer.u8( 10 ); writer.u8( 11 ); writer.u8( 12 ); writer.u8( 13 ); writer.u8( 14 ); writer.u8( 99 );
	uf::record::Reader reader( writer.data() );
	EXPECT_EQ( int( reader.u8() ), 1 );
	auto section = reader.window( (size_t) reader.varint() );
	EXPECT_EQ( section.remaining(), size_t(5) );
	EXPECT_EQ( int( section.u8() ), 10 ); // reads some of it: not all
	EXPECT_EQ( int( reader.u8() ), 99 ); EXPECT_TRUE( reader.ok() ); // the reader is past it all the same
	auto past = reader.window( 4 ); EXPECT_FALSE( reader.ok() ); EXPECT_TRUE( past.u8() == 0 );
})

// What an entity's record says (`test Record`)
#include <uf/engine/record/entity.h>
#include <uf/engine/object/behaviors/lua.h>
#include <uf/ext/lua/record.h>
#include <uf/utils/math/physics.h>

namespace {
	pod::Transform<> at( float x, float y, float z ) {
		pod::Transform<> transform;
		transform.position = { x, y, z };
		return transform;
	}
	struct NoStateKnown {};
}

TEST(Record_AnEntityThatIsWhereItsMapPutItAndRunsNothingIsPristineAndNothingIsKept, {
	uf::Object entity;
	entity.getComponent<pod::Transform<>>() = at( 1, 2, 3 );
	auto capture = uf::record::capture( entity, at( 1, 2, 3 ) );
	EXPECT_TRUE( capture.kind == uf::record::Kind::PRISTINE );
	EXPECT_TRUE( capture.bytes.empty() );
	entity.getComponent<pod::Transform<>>() = at( 1.0005f, 2, 3 );
	EXPECT_TRUE( uf::record::capture( entity, at( 1, 2, 3 ) ).kind == uf::record::Kind::PRISTINE );
})

TEST(Record_AnEntityThatHasMovedIsDirtyAndItsRecordPutsItBackWithinWhatIsKept, {
	uf::Object entity, again;
	auto& transform = entity.getComponent<pod::Transform<>>();
	transform = at( 10.25f, -3.5f, 7.125f );
	transform.orientation = unit( 0.1f, 0.7f, -0.2f, 0.6f );
	transform.scale = { 1, 2, 1 };
	auto capture = uf::record::capture( entity, at( 0, 0, 0 ) );
	EXPECT_TRUE( capture.kind == uf::record::Kind::DIRTY );
	EXPECT_EQ( capture.bytes.size(), size_t(32) );

	again.getComponent<pod::Transform<>>() = at( 0, 0, 0 );
	EXPECT_TRUE( uf::record::apply( again, capture.bytes ) );
	auto& back = again.getComponent<pod::Transform<>>();
	EXPECT_TRUE( back.position.x == 10.25f && back.position.y == -3.5f && back.position.z == 7.125f );
	EXPECT_TRUE( apart( back.orientation, transform.orientation ) < 1.0e-3f );
	EXPECT_NEAR( back.scale.y, 2.0f, 0.0f );
	uf::stl::vector<uint8_t> cut( capture.bytes.begin(), capture.bytes.begin() + 10 );
	EXPECT_FALSE( uf::record::apply( again, cut ) );
	EXPECT_FALSE( uf::record::apply( again, {} ) );
})

TEST(Record_ABodyThatMovesIsKeptByHowFastAndASleepingOneIsNot, {
	pod::World world;
	uf::Object entity, again;
	auto& body = uf::physics::create( world, entity, 1.0f );
	uf::physics::initialize( body, pod::Sphere{ 0.5f } );
	EXPECT_TRUE( uf::record::capture( entity, entity.getComponent<pod::Transform<>>() ).kind == uf::record::Kind::PRISTINE ); // at rest
	body.velocity = { 1.5f, -0.25f, 0.0f }; body.angularVelocity = { 0.0f, 3.0f, 0.0f };
	auto capture = uf::record::capture( entity, entity.getComponent<pod::Transform<>>() );
	EXPECT_TRUE( capture.kind == uf::record::Kind::DIRTY );
	EXPECT_TRUE( capture.bytes.size() <= size_t(12) );

	auto& other = uf::physics::create( world, again, 1.0f );
	uf::physics::initialize( other, pod::Sphere{ 0.5f } );
	EXPECT_TRUE( uf::record::apply( again, capture.bytes ) );
	EXPECT_NEAR( other.velocity.x, 1.5f, 1.0f / 128 ); EXPECT_NEAR( other.velocity.y, -0.25f, 1.0f / 128 ); EXPECT_NEAR( other.angularVelocity.y, 3.0f, 1.0f / 256 );
	uf::physics::destroy( entity ); uf::physics::destroy( again );
})

TEST(Record_AnEntityThatRunsABehaviorNotSaidToHoldNothingIsComplexUntilItIs, {
	uf::Object entity;
	entity.addBehavior( pod::Behavior{ .type = TYPE( NoStateKnown ) } );
	auto capture = uf::record::capture( entity, entity.getComponent<pod::Transform<>>() );
	EXPECT_TRUE( capture.kind == uf::record::Kind::COMPLEX );
	EXPECT_FALSE( capture.why.empty() );
	uf::record::allow( TYPE_HASH( NoStateKnown ) );
	EXPECT_TRUE( uf::record::allowed( TYPE_HASH( NoStateKnown ) ) );
	EXPECT_TRUE( uf::record::capture( entity, entity.getComponent<pod::Transform<>>() ).kind == uf::record::Kind::PRISTINE );
	uf::record::disallow( TYPE_HASH( NoStateKnown ) ); // (the set is the process's: run again, it would start allowed)
})

#if UF_USE_LUA
TEST(Record_ATableOfAScriptIsReadBackAsItWasAndWhatIsNotAValueIsRefused, {
	sol::state lua;
	lua.open_libraries( sol::lib::base );
	sol::table table = lua.script( "return { open = true, at = 0.25, count = 3, name = 'door', parts = { 1, 2, { x = 5 } }, [7] = 'seven' }" );
	uf::record::Writer writer;
	EXPECT_TRUE( ext::lua::pack( table, writer ) );
	uf::record::Reader reader( writer.data() );
	sol::table back = ext::lua::unpack( reader, lua );
	EXPECT_TRUE( reader.ok() && reader.remaining() == 0 );
	EXPECT_TRUE( back["open"].get<bool>() ); EXPECT_NEAR( back["at"].get<double>(), 0.25, 0.0 ); EXPECT_TRUE( back["count"].get<int>() == 3 ); EXPECT_EQ( back["name"].get<std::string>(), std::string( "door" ) );
	EXPECT_TRUE( back["parts"][2].get<int>() == 2 && back["parts"][3]["x"].get<int>() == 5 ); EXPECT_EQ( back[7].get<std::string>(), std::string( "seven" ) );
	uf::record::Writer small; ext::lua::pack( sol::make_object( lua, 3 ), small ); EXPECT_EQ( small.size(), size_t(2) );
	uf::record::Writer refused;
	EXPECT_FALSE( ext::lua::pack( lua.script( "return function() end" ), refused ) );
	EXPECT_FALSE( ext::lua::pack( lua.script( "return { f = function() end }" ), refused ) );
	EXPECT_FALSE( ext::lua::pack( lua.script( "return { { { { { { { 1 } } } } } } }" ), refused ) );
	uf::record::Reader cut( writer.data().data(), 3 ); EXPECT_TRUE( ext::lua::unpack( cut, lua ).get_type() == sol::type::lua_nil ); EXPECT_FALSE( cut.ok() );
})

TEST(Record_AnEntityWhoseScriptsAllSaidWhatTheyHoldIsKeptByIt, {
	if ( !ext::lua::enabled ) return;
	sol::state& lua = ext::lua::state;
	lua.script( "record_test_state = 2; record_test_at = 0.75; function record_test_pack() return { state = record_test_state, at = record_test_at } end; function record_test_unpack( t ) record_test_state = t.state; record_test_at = t.at end; function record_test_nothing() end" );
	uf::Object entity;
	auto& metadata = entity.getComponent<uf::LuaBehavior::Metadata>();
	// a script ran and said nothing of what it holds: not one that can be let go of
	metadata.scripts = 1;
	EXPECT_TRUE( uf::record::capture( entity, entity.getComponent<pod::Transform<>>() ).kind == uf::record::Kind::COMPLEX );
	// it says that it holds nothing
	metadata.packs.push_back( { lua["record_test_nothing"], LUA_FUN() } );
	EXPECT_TRUE( uf::record::capture( entity, entity.getComponent<pod::Transform<>>() ).kind == uf::record::Kind::PRISTINE );
	// a second says what it holds
	metadata.scripts = 2;
	metadata.packs.push_back( { lua["record_test_pack"], lua["record_test_unpack"] } );
	auto capture = uf::record::capture( entity, entity.getComponent<pod::Transform<>>() );
	EXPECT_TRUE( capture.kind == uf::record::Kind::DIRTY );
	EXPECT_TRUE( capture.bytes.size() < size_t(40) );

	// what it said is what it is given when the entity is made again
	lua.script( "record_test_state = 0; record_test_at = 0" );
	EXPECT_TRUE( uf::record::ready( entity ) );
	EXPECT_TRUE( uf::record::settle( entity, capture.bytes ) );
	EXPECT_TRUE( lua["record_test_state"].get<int>() == 2 ); EXPECT_NEAR( lua["record_test_at"].get<double>(), 0.75, 0.0 );
	metadata.scripts = 3;
	EXPECT_FALSE( uf::record::ready( entity ) );
	metadata.packs.clear();
	lua.script( "record_test_state = nil; record_test_at = nil; record_test_pack = nil; record_test_unpack = nil; record_test_nothing = nil" );
})
#endif

#include <uf/engine/record/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/property/entity.h>

// what of what an entity is said to be is otherwise now (a counter's value changed in play) is what its record keeps of its properties, and it is what
// one made again from the same description is given back; one back at what it was said to be keeps nothing (`test Record`)
TEST(Record_APropertyChangedInPlayComesBack, {
	auto& scene = uf::scene::getCurrentScene();
	uf::Serializer said;
	said.deserialize( uf::stl::string( R"({ "name": "zz counter", "behaviors": [ "CounterBehavior" ], "metadata": { "counter": { "value": 1, "max": 10 } } })" ) );
	auto* counted = scene.loadChildPointer( said, true );
	auto* again = scene.loadChildPointer( said, true );
	EXPECT_TRUE( counted && again );
	if ( !counted || !again ) return;
	EXPECT_TRUE( uf::record::capture( *counted, counted->getComponent<pod::Transform<>>() ).kind == uf::record::Kind::PRISTINE );
	EXPECT_TRUE( uf::property::set( *counted, "counter.value", ext::json::Value( 7 ) ).empty() );
	const auto changed = uf::record::changedOf( *counted );
	EXPECT_TRUE( changed.size() == 1 && changed[0] == "counter.value" );
	const auto capture = uf::record::capture( *counted, counted->getComponent<pod::Transform<>>() );
	EXPECT_TRUE( capture.kind == uf::record::Kind::DIRTY );
	EXPECT_TRUE( uf::record::settle( *again, capture.bytes ) );
	EXPECT_NEAR( uf::property::get( *again, "counter.value" ).as<float>( -1.0f ), 7.0f, 1.0e-5f );
	EXPECT_NEAR( uf::property::get( *again, "counter.max" ).as<float>( -1.0f ), 10.0f, 1.0e-5f ); // (what it says of what was not changed)
	uf::property::set( *counted, "counter.value", ext::json::Value( 1 ) );
	EXPECT_TRUE( uf::record::capture( *counted, counted->getComponent<pod::Transform<>>() ).kind == uf::record::Kind::PRISTINE );
	counted->queueDeletion();
	again->queueDeletion();
})
