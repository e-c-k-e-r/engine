#include <uf/config.h>
#include <uf/engine/ext.h>
#include "behavior.h"
#include "../behavior.h"

#include <uf/engine/graph/graph.h>
#include <uf/utils/io/console.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/math/quaternion.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/utils/time/time.h>

#include <algorithm>
#include <cmath>
#include <sstream>

UF_BEHAVIOR_REGISTER_CPP(ext::NavAgentBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::NavAgentBehavior, ticks = true, renders = false, thread = "")
#define this (&self)

namespace {
	pod::Vector3f worldOf( uf::Object& agent ) { return uf::transform::flatten( agent.getComponent<pod::Transform<>>() ).position; }
	float wrap( float angle ) { while ( angle > 3.14159265f ) angle -= 6.2831853f; while ( angle < -3.14159265f ) angle += 6.2831853f; return angle; }
	void play( uf::Object& self, ext::NavAgentBehavior::Metadata& metadata, const uf::stl::string& name, float speed ) {
		if ( !self.hasComponent<pod::Graph>() ) return;
		if ( metadata.playing == name ) return;
		metadata.playing = name;
		uf::graph::animate( self.getComponent<pod::Graph>(), name, speed );
	}
	// the town's day: a clock that goes from where it was set
	double& dayOffset() { static double offset = 0.0; return offset; }
	bool inHours( float hour, float from, float to ) { return from <= to ? ( from <= hour && hour < to ) : ( hour >= from || hour < to ); } // a stop that goes over midnight: 22 to 7
	bool active( const ext::NavAgentBehavior::Stop& stop, float hour ) { return !stop.timed || inHours( hour, stop.from, stop.to ); }
	uf::stl::vector<uf::Object*>& instances();
	float random( ext::NavAgentBehavior::Metadata& metadata ) { // (xorshift: [0, 1))
		uint32_t& x = metadata.random;
		x ^= x << 13; x ^= x >> 17; x ^= x << 5;
		return ( x >> 8 ) * ( 1.0f / 16777216.0f );
	}
	// push away from nearer agents, up to `radius` a second, none without a floor
	pod::Vector3f separation( uf::Object& self, const pod::Vector3f& at, float radius ) {
		pod::Vector3f push = {};
		for ( auto* other : instances() ) {
			if ( other == &self ) continue;
			const pod::Vector3f d = at - worldOf( *other );
			const float flat = std::sqrt( d.x * d.x + d.z * d.z );
			if ( flat >= radius || std::abs( d.y ) > 1.5f ) continue;
			if ( flat < 1.0e-3f ) { push.x += ( self.getUid() < other->getUid() ? 1.0f : -1.0f ); continue; }
			const float weight = ( radius - flat ) / radius;
			push.x += d.x / flat * weight; push.z += d.z / flat * weight;
		}
		return push * radius;
	}
	// doors found from time to time, not every frame
	const uf::stl::vector<uf::Object*>& doors( double now ) {
		static uf::stl::vector<uf::Object*> list; static double found = -1.0e9; static void* scene = NULL;
		void* current = &uf::scene::getCurrentScene();
		if ( now - found < 3.0 && scene == current ) return list;
		found = now; scene = current; list.clear();
		for ( auto* entity : uf::scene::getCurrentScene().getGraph() ) {
			if ( !entity->hasComponent<uf::Serializer>() || !entity->hasComponent<pod::Transform<>>() ) continue;
			if ( !entity->getComponent<uf::Serializer>().contains( "door" ) ) continue;
			list.emplace_back( (uf::Object*) entity );
		}
		return list;
	}
	void openDoors( uf::Object& self, ext::NavAgentBehavior::Metadata& metadata, const pod::Vector3f& at ) {
		const double now = uf::time::current;
		if ( now - metadata.doorsLooked < 0.25 ) return;
		metadata.doorsLooked = now;
		for ( auto* door : doors( now ) ) {
			const pod::Vector3f d = uf::transform::flatten( door->getComponent<pod::Transform<>>() ).position - at;
			if ( d.x * d.x + d.z * d.z > metadata.settings.doors.range * metadata.settings.doors.range || std::abs( d.y ) > 3.0f ) continue;
			auto& when = metadata.opened[door->getUid()];
			if ( now - when < metadata.settings.doors.cooldown ) continue;
			when = now;
			ext::json::Value payload; payload["input"] = "Open"; payload["caller"] = self.getUid(); payload["user"] = self.getUid(); payload["uid"] = door->getUid();
			door->lazyCallHook( "io:Input.%UID%", payload );
		}
	}
	uf::stl::vector<uf::Object*>& instances() {
		static auto* list = new uf::stl::vector<uf::Object*>;
		return *list;
	}
	uf::stl::string describe( const uf::stl::vector<uf::stl::string>& arguments ) {
		std::ostringstream out;
		auto number = []( const uf::stl::string& text ) { return (float) std::strtod( text.c_str(), NULL ); };
		if ( arguments.empty() || arguments[0].empty() ) {
			for ( size_t i = 0; i < instances().size(); ++i ) {
				auto& agent = *instances()[i]; auto& metadata = agent.getComponent<ext::NavAgentBehavior::Metadata>(); const auto at = worldOf( agent );
				out << i << ": " << agent.getName() << " uid=" << agent.getUid() << " " << metadata.status << " at " << at.x << " " << at.y << " " << at.z << " place=" << ext::NavBehavior::placeAt( at ) << ( metadata.settings.home.empty() ? "" : " home=" + metadata.settings.home ) << "\n";
			}
			return instances().empty() ? "no agents in the scene" : out.str();
		}
		if ( arguments[0] == "time" ) {
			if ( arguments.size() > 1 ) dayOffset() += number( arguments[1] ) - ext::NavAgentBehavior::hour();
			out << "hour " << ext::NavAgentBehavior::hour();
			return out.str();
		}
		if ( arguments[0] == "doors" ) {
			for ( auto* door : doors( -1.0e9 ) ) { const auto at = worldOf( *door ); out << door->getUid() << ": " << door->getName() << " at " << at.x << " " << at.y << " " << at.z << " place=" << ext::NavBehavior::placeAt( at ) << "\n"; }
			return out.str().empty() ? "no doors in the scene" : out.str();
		}
		if ( arguments.size() < 2 ) return "agent, agent <index|name|all> goto <x y z|place>, agent <index|name|all> stop, agent <index|name|all> wander [on|off]";
		size_t done = 0, refused = 0;
		for ( size_t i = 0; i < instances().size(); ++i ) {
			auto& agent = *instances()[i];
			if ( arguments[0] != "all" && arguments[0] != std::to_string( i ) && agent.getName() != arguments[0] ) continue;
			if ( arguments[1] == "stop" ) { ext::NavAgentBehavior::stop( agent ); ++done; continue; }
			if ( arguments[1] == "wander" ) { ext::NavAgentBehavior::wander( agent, arguments.size() < 3 || arguments[2] != "off" ); ++done; continue; }
			if ( arguments[1] != "goto" || arguments.size() < 3 ) return "agent <index|name|all> goto <x y z|place>";
			uf::stl::string place = arguments[2];
			for ( size_t k = 3; k < arguments.size(); ++k ) place += " " + arguments[k];
			const bool numeric = arguments.size() >= 5 && ( std::isdigit( (unsigned char) arguments[2][0] ) || arguments[2][0] == '-' );
			( numeric ? ext::NavAgentBehavior::goTo( agent, { number( arguments[2] ), number( arguments[3] ), number( arguments[4] ) } ) : ext::NavAgentBehavior::goToPlace( agent, place ) ) ? ++done : ++refused;
		}
		out << done << " agents sent, " << refused << " with no way";
		return out.str();
	}
}

void ext::NavAgentBehavior::initialize( uf::Object& self ) {
	auto& metadata = this->getComponent<ext::NavAgentBehavior::Metadata>();
	auto& metadataJson = this->getComponent<uf::Serializer>();
	UF_BEHAVIOR_METADATA_BIND_SERIALIZER_HOOKS(metadata, metadataJson);
	instances().push_back( &self );
	static bool commanded = false;
	if ( !commanded ) {
		commanded = true;
		uf::console::registerCommand( "agent", "The characters that walk the navigation mesh: `agent` (list), `agent <index|name|all> goto <x y z|place>`, `agent <index|name|all> stop`", []( const uf::stl::vector<uf::stl::string>& arguments ) -> uf::stl::string { return describe( arguments ); });
	}
}
void ext::NavAgentBehavior::tick( uf::Object& self ) {
	const uint32_t token = this->wakeToken();
	auto& metadata = this->getComponent<ext::NavAgentBehavior::Metadata>();
	auto& transform = this->getComponent<pod::Transform<>>();
	const float dt = std::min( (float) uf::time::delta, 0.1f );

	if ( !metadata.grounded ) {
		if ( !ext::NavBehavior::available() ) { this->stayAwake( uf::scene::SLEEP_NAV ); return; }
		const pod::Vector3f at = worldOf( self ); float y;
		if ( ext::NavBehavior::floorAt( at, 2.0f, 4.0f, y ) ) transform.position.y += y - at.y;
		metadata.grounded = true;
		play( self, metadata, metadata.settings.idle, 1.0f );
	}
	if ( !metadata.random ) metadata.random = ( 2463534242u ^ uint32_t( self.getUid() * 2654435761u ) ) | 1u;
	pod::Vector3f at = worldOf( self );
	if ( !metadata.moving ) {
		const pod::Vector3f push = metadata.settings.avoid.radius > 0.0f ? separation( self, at, metadata.settings.avoid.radius * 0.5f ) : pod::Vector3f{};
		if ( push.x != 0.0f || push.z != 0.0f ) {
			const pod::Vector3f to = at + push * dt; float y;
			if ( ext::NavBehavior::floorAt( to, 0.6f, 1.0f, y ) ) { transform.position = transform.position + pod::Vector3f{ to.x - at.x, y - at.y, to.z - at.z }; at = worldOf( self ); }
		}
		if ( !metadata.settings.wander.enabled ) { if ( push.x != 0.0f || push.z != 0.0f ) this->stayAwake( uf::scene::SLEEP_NAV ); else this->sleepAt( uf::scene::SLEEP_NAV, token ); return; }
		if ( metadata.waiting < 0.0f ) metadata.waiting = metadata.settings.wander.pauseMin + random( metadata ) * std::max( metadata.settings.wander.pauseMax - metadata.settings.wander.pauseMin, 0.0f );
		metadata.waiting -= dt;
		if ( !metadata.settings.wander.routine.empty() && metadata.stop > 0 && !active( metadata.settings.wander.routine[( metadata.stop - 1 ) % metadata.settings.wander.routine.size()], ext::NavAgentBehavior::hour() ) ) metadata.waiting = std::min( metadata.waiting, 0.0f );
		if ( metadata.waiting <= 0.0f ) {
			metadata.waiting = -1.0f;
			const auto& places = metadata.settings.wander.places;
			const float pick[3] = { random( metadata ), random( metadata ), random( metadata ) };
			pod::Vector3f target;
			// routine: places in order, repeated, by the hour. `@home` is where it lives, unknown places are passed
			const auto& routine = metadata.settings.wander.routine;
			const float now = ext::NavAgentBehavior::hour();
			uf::stl::string place;
			bool went = false;
			for ( size_t tried = 0; !routine.empty() && tried < routine.size() && !went; ++tried ) {
				const auto& stop = routine[metadata.stop++ % routine.size()];
				if ( !active( stop, now ) ) continue;
				place = stop.place == "@home" ? metadata.settings.home : stop.place;
				went = ext::NavBehavior::randomPoint( place, pick, target ) && ext::NavAgentBehavior::goTo( self, target );
			}
			if ( routine.empty() ) {
				place = places.empty() ? uf::stl::string() : places[std::min<size_t>( places.size() - 1, size_t( random( metadata ) * places.size() ) )];
				if ( ext::NavBehavior::randomPoint( place, pick, target ) ) ext::NavAgentBehavior::goTo( self, target );
			}
		}
		this->stayAwake( uf::scene::SLEEP_NAV );
		return;
	}
	metadata.waiting = -1.0f;
	if ( metadata.settings.doors.range > 0.0f ) openDoors( self, metadata, at );

	const auto& steps = metadata.path.steps;
	while ( metadata.next < steps.size() ) {
		const pod::Vector3f d = steps[metadata.next].at - at;
		if ( std::sqrt( d.x * d.x + d.z * d.z ) > metadata.settings.arrive * ( metadata.next + 1 == steps.size() ? 0.5f : 1.0f ) || ( steps[metadata.next].kind == uf::nav::LADDER && std::abs( d.y ) > 0.1f ) ) break;
		metadata.from = steps[metadata.next].at; ++metadata.next;
	}
	if ( metadata.next >= steps.size() ) {
		metadata.moving = false; metadata.status = metadata.path.complete ? "arrived" : "no way";
		play( self, metadata, metadata.settings.idle, 1.0f );
		if ( metadata.settings.wander.enabled ) this->stayAwake( uf::scene::SLEEP_NAV ); else this->sleepAt( uf::scene::SLEEP_NAV, token );
		return;
	}
	const auto& step = steps[metadata.next];
	pod::Vector3f to = step.at - at;
	const float flat = std::sqrt( to.x * to.x + to.z * to.z );
	pod::Vector3f move = {};
	if ( step.kind == uf::nav::LADDER ) {
		const float length = std::max( std::abs( to.y ), 1.0e-4f );
		move = { 0, to.y / length * std::min( length, metadata.settings.speed * 0.5f * dt ), 0 };
		if ( flat > 0.05f ) { move.x = to.x / flat * std::min( flat, metadata.settings.speed * dt ); move.z = to.z / flat * std::min( flat, metadata.settings.speed * dt ); }
	} else if ( flat > 1.0e-4f ) {
		const float stepLength = std::min( flat, metadata.settings.speed * dt );
		move.x = to.x / flat * stepLength; move.z = to.z / flat * stepLength;
		const pod::Vector3f leg = step.at - metadata.from; const float legFlat = std::sqrt( leg.x * leg.x + leg.z * leg.z );
		const pod::Vector3f here = at + move - metadata.from;
		const float along = legFlat > 1.0e-4f ? std::clamp( std::sqrt( here.x * here.x + here.z * here.z ) / legFlat, 0.0f, 1.0f ) : 1.0f;
		move.y = metadata.from.y + leg.y * along - at.y;
	}
	if ( metadata.settings.avoid.radius > 0.0f ) {
		const pod::Vector3f push = separation( self, at, metadata.settings.avoid.radius );
		if ( push.x != 0.0f || push.z != 0.0f ) {
			const pod::Vector3f to = at + move + push * dt; float y;
			if ( ext::NavBehavior::floorAt( to, 0.6f, 1.0f, y ) ) { move.x += push.x * dt; move.z += push.z * dt; move.y = y - at.y; }
		}
	}
	transform.position = transform.position + move;
	// facing where it goes, at the rate that it turns
	if ( flat > 0.05f ) {
		const float want = std::atan2( to.x, to.z );
		if ( !metadata.yawKnown ) { metadata.yaw = want; metadata.yawKnown = true; }
		const float turn = metadata.settings.turn * dt, diff = wrap( want - metadata.yaw );
		metadata.yaw = wrap( metadata.yaw + std::clamp( diff, -turn, turn ) );
		transform.orientation = uf::quaternion::axisAngle<float>( pod::Vector3f{ 0, 1, 0 }, metadata.yaw );
	}
	metadata.status = "walking";
	play( self, metadata, metadata.settings.walk, metadata.settings.speed / std::max( metadata.settings.stride, 0.01f ) );
	this->stayAwake( uf::scene::SLEEP_NAV );
}
static uf::StaticInitialization NavAgentBehaviorSleeper( []{ uf::scene::registerSleeper( &ext::NavAgentBehavior::tick, uf::scene::SLEEP_NAV ); } );
void ext::NavAgentBehavior::render( uf::Object& self ){}
void ext::NavAgentBehavior::destroy( uf::Object& self ){
	auto& list = instances();
	list.erase( std::remove( list.begin(), list.end(), &self ), list.end() );
}
void ext::NavAgentBehavior::Metadata::serialize( uf::Object& self, uf::Serializer& serializer ){
	serializer["agent"]["speed"] = /*this->*/settings.speed;
	serializer["agent"]["turn"] = /*this->*/settings.turn;
	serializer["agent"]["arrive"] = /*this->*/settings.arrive;
	serializer["agent"]["stride"] = /*this->*/settings.stride;
	serializer["agent"]["idle"] = /*this->*/settings.idle;
	serializer["agent"]["walk"] = /*this->*/settings.walk;
	serializer["agent"]["home"] = /*this->*/settings.home;
	for ( size_t i = 0; i < settings.wander.routine.size(); ++i ) {
		const auto& stop = settings.wander.routine[i];
		if ( !stop.timed ) { serializer["agent"]["wander"]["routine"][i] = stop.place; continue; }
		serializer["agent"]["wander"]["routine"][i]["place"] = stop.place; serializer["agent"]["wander"]["routine"][i]["from"] = stop.from; serializer["agent"]["wander"]["routine"][i]["to"] = stop.to;
	}
	serializer["agent"]["wander"]["enabled"] = /*this->*/settings.wander.enabled;
	serializer["agent"]["wander"]["pause"][0] = /*this->*/settings.wander.pauseMin;
	serializer["agent"]["wander"]["pause"][1] = /*this->*/settings.wander.pauseMax;
	serializer["agent"]["avoid"]["radius"] = /*this->*/settings.avoid.radius;
	serializer["agent"]["doors"]["range"] = /*this->*/settings.doors.range;
	serializer["agent"]["doors"]["cooldown"] = /*this->*/settings.doors.cooldown;
}
void ext::NavAgentBehavior::Metadata::deserialize( uf::Object& self, uf::Serializer& serializer ){
	/*this->*/settings.speed = serializer["agent"]["speed"].as( /*this->*/settings.speed );
	/*this->*/settings.turn = serializer["agent"]["turn"].as( /*this->*/settings.turn );
	/*this->*/settings.arrive = serializer["agent"]["arrive"].as( /*this->*/settings.arrive );
	/*this->*/settings.stride = serializer["agent"]["stride"].as( /*this->*/settings.stride );
	/*this->*/settings.idle = serializer["agent"]["idle"].as( /*this->*/settings.idle );
	/*this->*/settings.walk = serializer["agent"]["walk"].as( /*this->*/settings.walk );
	/*this->*/settings.wander.enabled = serializer["agent"]["wander"]["enabled"].as( /*this->*/settings.wander.enabled );
	/*this->*/settings.wander.pauseMin = serializer["agent"]["wander"]["pause"][0].as( /*this->*/settings.wander.pauseMin );
	/*this->*/settings.wander.pauseMax = serializer["agent"]["wander"]["pause"][1].as( /*this->*/settings.wander.pauseMax );
	/*this->*/settings.home = serializer["agent"]["home"].as( /*this->*/settings.home );
	/*this->*/settings.wander.routine.clear();
	ext::json::forEach( serializer["agent"]["wander"]["routine"], [&]( ext::json::Value& value ){
		ext::NavAgentBehavior::Stop stop;
		if ( ext::json::isObject( value ) ) { stop.place = value["place"].as<uf::stl::string>( "" ); stop.timed = !ext::json::isNull( value["from"] ) || !ext::json::isNull( value["to"] ); stop.from = value["from"].as<float>( 0.0f ); stop.to = value["to"].as<float>( 24.0f ); }
		else stop.place = value.as<uf::stl::string>( "" );
		/*this->*/settings.wander.routine.emplace_back( stop );
	} );
	/*this->*/settings.wander.places.clear();
	ext::json::forEach( serializer["agent"]["wander"]["places"], [&]( ext::json::Value& value ){ /*this->*/settings.wander.places.emplace_back( value.as<uf::stl::string>() ); } );
	/*this->*/settings.avoid.radius = serializer["agent"]["avoid"]["radius"].as( /*this->*/settings.avoid.radius );
	/*this->*/settings.doors.range = serializer["agent"]["doors"]["range"].as( /*this->*/settings.doors.range );
	/*this->*/settings.doors.cooldown = serializer["agent"]["doors"]["cooldown"].as( /*this->*/settings.doors.cooldown );
}
#undef this

bool ext::NavAgentBehavior::goTo( uf::Object& agent, const pod::Vector3f& at ) {
	auto& metadata = agent.getComponent<ext::NavAgentBehavior::Metadata>();
	const pod::Vector3f here = uf::transform::flatten( agent.getComponent<pod::Transform<>>() ).position;
	uf::nav::Path path;
	if ( !ext::NavBehavior::route( here, at, path ) || path.steps.size() < 2 ) { metadata.status = "no way"; return false; }
	metadata.path = std::move( path ); metadata.next = 1; metadata.from = metadata.path.steps[0].at; metadata.goal = at;
	metadata.moving = true; metadata.status = "walking";
	agent.wake();
	return true;
}
bool ext::NavAgentBehavior::goToPlace( uf::Object& agent, const uf::stl::string& place ) {
	pod::Vector3f at;
	if ( !ext::NavBehavior::placeTarget( uf::transform::flatten( agent.getComponent<pod::Transform<>>() ).position, place, at ) ) return false;
	return goTo( agent, at );
}
float ext::NavAgentBehavior::hour() {
	const double scale = uf::config["engine"]["ext"]["nav"]["day"]["scale"].as<double>( 60.0 ), start = uf::config["engine"]["ext"]["nav"]["day"]["start"].as<double>( 8.0 );
	const double hours = start + dayOffset() + uf::time::current * scale / 3600.0;
	return (float) ( hours - 24.0 * std::floor( hours / 24.0 ) );
}
void ext::NavAgentBehavior::wander( uf::Object& agent, bool on ) {
	auto& metadata = agent.getComponent<ext::NavAgentBehavior::Metadata>();
	metadata.settings.wander.enabled = on; metadata.waiting = -1.0f;
	agent.wake();
}
void ext::NavAgentBehavior::stop( uf::Object& agent ) {
	auto& metadata = agent.getComponent<ext::NavAgentBehavior::Metadata>();
	metadata.moving = false; metadata.status = "idle";
	agent.wake();
}
