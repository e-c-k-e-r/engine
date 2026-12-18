#include "behavior.h"

#include <uf/engine/io/io.h>
#include <uf/engine/record/record.h>
#include <uf/engine/record/entity.h>
#include <uf/engine/property/entity.h>
#include <uf/utils/singletons/pre_main.h>

UF_BEHAVIOR_REGISTER_CPP(ext::TextMessageBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::TextMessageBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using Metadata = ext::TextMessageBehavior::Metadata;
	using Kind = uf::io::Kind;

	void changed( uf::Entity& entity, const uf::property::Property& ) {}
	static uf::StaticInitialization textMessageProperties( []{ uf::property::bind<ext::TextMessageBehavior::Metadata>( ::changed ); } );
}

void ext::TextMessageBehavior::show( uf::Object& self, size_t activator ) {
	const auto& m = this->getComponent<Metadata>();
	uf::io::fire( self, "OnShowMessage", uf::io::Parameter( m.text ), activator );
}

void ext::TextMessageBehavior::initialize( uf::Object& self ) {
	auto& m = this->getComponent<Metadata>();
	auto& json = this->getComponent<uf::Serializer>();
	UF_BEHAVIOR_METADATA_BIND_SERIALIZER_HOOKS( m, json );
	UF_BEHAVIOR_METADATA_BIND_RECORD_HOOKS( m );
	auto& links = uf::io::attach( self );

	const auto in = [&]( const char* name, Kind kind, const char* description, uf::io::Handler handler ) { uf::io::declare( self, uf::io::Input{ name, kind, description, handler } ); };
	const auto by = []( const uf::io::Message& msg ) { return msg.activator ? msg.activator : msg.caller; };
	in( "Display", Kind::NONE, "it is shown", [=]( uf::Entity& e, const uf::io::Message& msg ) { show( e.as<uf::Object>(), by( msg ) ); } );
	// (Dark's: a frob; else a use is not its, and is the entity's OnUse)
	if ( m.use ) in( "Use", Kind::NONE, "a use: it is shown", [=]( uf::Entity& e, const uf::io::Message& msg ) { show( e.as<uf::Object>(), by( msg ) ); } );
	// (Dark's: what its links send it)
	if ( !links.signals.empty() ) in( "TurnOn", Kind::NONE, "as Display", [=]( uf::Entity& e, const uf::io::Message& msg ) { show( e.as<uf::Object>(), by( msg ) ); } );
	uf::io::declare( self, uf::io::Output{ "OnShowMessage", Kind::STRING, "it is shown: its text" } );
}
void ext::TextMessageBehavior::tick( uf::Object& self ) {}
void ext::TextMessageBehavior::render( uf::Object& self ) {}
void ext::TextMessageBehavior::destroy( uf::Object& self ) {}
#undef this

const uf::property::Table& ext::TextMessageBehavior::Metadata::properties() {
	using Self = ext::TextMessageBehavior::Metadata;
	static const auto table = uf::property::table<Self>( "textMessage", {
		UF_PROPERTY( text, "textMessage.text", "what it says" ),
		UF_PROPERTY( time, "textMessage.time", "seconds it is shown for" ).min( 0 ),
		UF_PROPERTY( colour, "textMessage.colour", "its colour" ),
		UF_PROPERTY( use, "textMessage.use", "a use shows it" ),
	} );
	return table;
}
void ext::TextMessageBehavior::Metadata::serialize( uf::Object& self, uf::Serializer& serializer ) {
	uf::property::save( properties(), this, serializer, true );
}
void ext::TextMessageBehavior::Metadata::deserialize( uf::Object& self, uf::Serializer& serializer ) {
	uf::property::load( properties(), this, serializer );
	loaded = true;
}
// what a record keeps: nothing (it holds nothing that changes)
void ext::TextMessageBehavior::Metadata::pack( uf::Object& self, uf::record::Writer& writer ) {}
void ext::TextMessageBehavior::Metadata::unpack( uf::Object& self, uf::record::Reader& reader ) {}
