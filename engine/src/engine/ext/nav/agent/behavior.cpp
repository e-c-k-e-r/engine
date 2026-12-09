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
				out << i << ": " << agent.getName() << " uid=" << agent.getUid() << " " << metadata.status << " at " << at.x << " " << at.y << " " << at.z << " place=" << ext::NavBehavior::placeAt( at ) << "\n";
			}
			return instances().empty() ? "no agents in the scene" : out.str();
		}
		if ( arguments.size() < 2 ) return "agent, agent <index|name|all> goto <x y z|place>, agent <index|name|all> stop";
		size_t done = 0, refused = 0;
		for ( size_t i = 0; i < instances().size(); ++i ) {
			auto& agent = *instances()[i];
			if ( arguments[0] != "all" && arguments[0] != std::to_string( i ) && agent.getName() != arguments[0] ) continue;
			if ( arguments[1] == "stop" ) { ext::NavAgentBehavior::stop( agent ); ++done; continue; }
			if ( arguments[1] != "goto" || arguments.size() < 3 ) return "agent <index|name|all> goto <x y z|place>";
			const bool numeric = arguments.size() >= 5 && ( std::isdigit( (unsigned char) arguments[2][0] ) || arguments[2][0] == '-' );
			( numeric ? ext::NavAgentBehavior::goTo( agent, { number( arguments[2] ), number( arguments[3] ), number( arguments[4] ) } ) : ext::NavAgentBehavior::goToPlace( agent, arguments[2] ) ) ? ++done : ++refused;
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
	if ( !metadata.moving ) { this->sleepAt( uf::scene::SLEEP_NAV, token ); return; }

	pod::Vector3f at = worldOf( self );
	const auto& steps = metadata.path.steps;
	while ( metadata.next < steps.size() ) {
		const pod::Vector3f d = steps[metadata.next].at - at;
		if ( std::sqrt( d.x * d.x + d.z * d.z ) > metadata.settings.arrive * ( metadata.next + 1 == steps.size() ? 0.5f : 1.0f ) || ( steps[metadata.next].kind == uf::nav::LADDER && std::abs( d.y ) > 0.1f ) ) break;
		metadata.from = steps[metadata.next].at; ++metadata.next;
	}
	if ( metadata.next >= steps.size() ) {
		metadata.moving = false; metadata.status = metadata.path.complete ? "arrived" : "no way";
		play( self, metadata, metadata.settings.idle, 1.0f );
		this->sleepAt( uf::scene::SLEEP_NAV, token );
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
}
void ext::NavAgentBehavior::Metadata::deserialize( uf::Object& self, uf::Serializer& serializer ){
	/*this->*/settings.speed = serializer["agent"]["speed"].as( /*this->*/settings.speed );
	/*this->*/settings.turn = serializer["agent"]["turn"].as( /*this->*/settings.turn );
	/*this->*/settings.arrive = serializer["agent"]["arrive"].as( /*this->*/settings.arrive );
	/*this->*/settings.stride = serializer["agent"]["stride"].as( /*this->*/settings.stride );
	/*this->*/settings.idle = serializer["agent"]["idle"].as( /*this->*/settings.idle );
	/*this->*/settings.walk = serializer["agent"]["walk"].as( /*this->*/settings.walk );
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
void ext::NavAgentBehavior::stop( uf::Object& agent ) {
	auto& metadata = agent.getComponent<ext::NavAgentBehavior::Metadata>();
	metadata.moving = false; metadata.status = "idle";
	agent.wake();
}
