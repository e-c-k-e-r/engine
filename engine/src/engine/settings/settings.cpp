#include <uf/engine/settings/settings.h>
#include <uf/engine/ext.h>
#include <uf/utils/io/file.h>
#include <uf/utils/io/vfs.h>
#include <uf/utils/io/fmt.h>
#include <uf/utils/hook/hook.h>
#include <uf/utils/string/ext.h>
#include <uf/utils/memory/map.h>
#include <uf/utils/renderer/backend.h>
#include <algorithm>

uf::stl::string uf::settings::directory = UF_IO_ROOT "configs/";
#if UF_ENV_DREAMCAST
uf::stl::string uf::settings::user = ""; // (a disc: the VMU's are its own format)
#else
uf::stl::string uf::settings::user = UF_IO_ROOT "configs/user.cfg";
#endif

namespace {
	uf::Serializer defaults; // what ships: what the user's are over
	uf::stl::map<uf::stl::string, ext::json::Value> users;
	struct Declared {
		uf::settings::Setting setting;
		size_t hook = 0; // its `changed`, bound
	};
	uf::stl::map<uf::stl::string, Declared> registry;

	// (no key is made on the way)
	const ext::json::Value* lookup( const ext::json::Value& tree, const uf::stl::string& name ) {
		const ext::json::Value* at = &tree;
		for ( auto& key : uf::string::split( name, "." ) ) {
			if ( !ext::json::isObject( *at ) || !at->contains( key ) ) return NULL;
			at = &(*at)[key];
		}
		return at;
	}
	ext::json::Value& make( ext::json::Value& tree, const uf::stl::string& name ) {
		ext::json::Value* at = &tree;
		for ( auto& key : uf::string::split( name, "." ) ) {
			if ( !ext::json::isObject( *at ) ) *at = ext::json::object();
			at = &(*at)[key];
		}
		return *at;
	}
	void erase( ext::json::Value& tree, const uf::stl::string& name ) {
		auto keys = uf::string::split( name, "." );
		ext::json::Value* at = &tree;
		for ( size_t i = 0; i + 1 < keys.size(); ++i ) {
			if ( !ext::json::isObject( *at ) || !at->contains( keys[i] ) ) return;
			at = &(*at)[keys[i]];
		}
		if ( ext::json::isObject( *at ) ) at->erase( keys.back() );
	}

	// JSON, else a word (a quoted one, unquoted)
	ext::json::Value word( uf::stl::string text ) {
		ext::json::Value value;
		if ( nlohmann::json::accept( text, true ) ) return ext::json::decode( value, text );
		if ( text.size() >= 2 && text.front() == '"' && text.back() == '"' ) text = text.substr( 1, text.size() - 2 );
		value = text;
		return value;
	}

	// its hook, then everyone's (`settings:Changed`: a family of them, input.binds.*)
	void changed( const uf::stl::string& name, const ext::json::Value& value, const ext::json::Value& previous ) {
		ext::json::Value payload;
		payload["name"] = name;
		payload["value"] = value;
		payload["previous"] = previous;
		uf::hooks.call( "settings:" + name, payload );
		uf::hooks.call( "settings:Changed", payload );
	}

	uf::stl::string allowed( const uf::settings::Setting& setting, const ext::json::Value& value ) {
		const auto& values = setting.values;
		if ( ext::json::isArray( values ) ) {
			for ( auto& v : values ) if ( v == value ) return "";
			return FMT_FORMAT( "{} is one of {}", setting.name, ext::json::encode( values ) );
		}
		if ( ext::json::isObject( values ) ) {
			if ( !value.is<float>() ) return FMT_FORMAT( "{} is a number", setting.name );
			float v = value.as<float>();
			if ( values.contains( "min" ) && v < values["min"].as<float>() ) return FMT_FORMAT( "{} is at least {}", setting.name, ext::json::encode( values["min"] ) );
			if ( values.contains( "max" ) && v > values["max"].as<float>() ) return FMT_FORMAT( "{} is at most {}", setting.name, ext::json::encode( values["max"] ) );
		}
		return "";
	}
}

void uf::settings::overlay( ext::json::Value& into, const ext::json::Value& from ) {
	if ( !ext::json::isObject( from ) || !ext::json::isObject( into ) ) { into = from; return; }
	ext::json::forEach( from, [&]( const uf::stl::string& key, const ext::json::Value& value ) {
		if ( ext::json::isObject( value ) && ext::json::isObject( into[key] ) ) overlay( into[key], value );
		else into[key] = value;
	});
}

uf::Serializer uf::settings::shipped() {
	uf::Serializer tree = ext::json::object();
	auto files = uf::vfs::list( uf::settings::directory, ".json" );
	for ( auto& file : files ) file = uf::io::filename( file ); // (the disk's list is of paths from the mount's root, the Dreamcast's from the directory's)
	std::sort( files.begin(), files.end() );
	for ( auto& file : files ) {
		uf::Serializer part;
		if ( !part.readFromFile( uf::settings::directory + file ) ) { UF_MSG_ERROR( "settings: {} could not be read", file ); continue; }
		uf::settings::overlay( tree, part );
	}
	if ( files.empty() ) UF_MSG_ERROR( "settings: no configs in {}", uf::settings::directory );
	if ( uf::io::exists( uf::io::root + "config.json" ) ) UF_MSG_WARNING( "settings: {}config.json is not read: the settings are in configs/", uf::io::root );
	return tree;
}

void uf::settings::load() {
	uf::config = uf::settings::shipped();
	::defaults = uf::config;
	::users.clear();

	uf::stl::string text;
	if ( !uf::settings::user.empty() && uf::io::exists( uf::settings::user ) && !uf::io::readAsString( text, uf::settings::user ) ) UF_MSG_ERROR( "settings: {} could not be read", uf::settings::user );
	size_t number = 0;
	for ( auto& line : uf::string::split( text, "\n" ) ) {
		++number;
		uf::stl::string name; ext::json::Value value;
		if ( !uf::settings::parse( line, name, value ) ) {
			if ( !name.empty() ) UF_MSG_WARNING( "settings: {}:{} has no value: {}", uf::settings::user, number, line );
			continue;
		}
		::make( uf::config, name ) = value;
		::users[name] = value;
	}
	// the launch's (`--name=value`): this run's, never kept
	for ( auto& argument : uf::arguments ) {
		size_t equals = argument.find( '=' );
		if ( !argument.starts_with( "--" ) || equals == uf::stl::string::npos || equals <= 2 ) continue;
		::make( uf::config, argument.substr( 2, equals - 2 ) ) = ::word( argument.substr( equals + 1 ) );
	}
	UF_MSG_DEBUG_IN( Engine, "settings: {} of the user's", ::users.size() );
}

bool uf::settings::save() {
	if ( uf::settings::user.empty() ) return false;
	uf::stl::string text = "// the user's settings, written by the engine (`set`, the settings menu): `name value`, the name a path in the settings\n";
	for ( auto& [name, value] : ::users ) text += uf::settings::line( name, value ) + "\n";
	return uf::io::write( uf::settings::user, text.data(), text.size() ) == text.size();
}

void uf::settings::declare( const Setting& setting, const std::function<void(ext::json::Value&)>& changed ) {
	uf::settings::undeclare( setting.name );
	auto& declared = ::registry[setting.name];
	declared.setting = setting;
	if ( changed ) declared.hook = uf::hooks.addHook( "settings:" + setting.name, changed );
}
void uf::settings::undeclare( const uf::stl::string& name ) {
	auto it = ::registry.find( name );
	if ( it == ::registry.end() ) return;
	if ( it->second.hook ) uf::hooks.removeHook( "settings:" + name, it->second.hook );
	::registry.erase( it );
}
const uf::settings::Setting* uf::settings::find( const uf::stl::string& name ) {
	auto it = ::registry.find( name );
	return it == ::registry.end() ? NULL : &it->second.setting;
}
uf::stl::vector<const uf::settings::Setting*> uf::settings::declared() {
	uf::stl::vector<const Setting*> list;
	for ( auto& [name, declared] : ::registry ) list.emplace_back( &declared.setting );
	return list;
}

ext::json::Value uf::settings::get( const uf::stl::string& name ) {
	auto* at = ::lookup( uf::config, name );
	return at ? *at : ext::json::null();
}
ext::json::Value uf::settings::fallback( const uf::stl::string& name ) {
	auto* at = ::lookup( ::defaults, name );
	return at ? *at : ext::json::null();
}
bool uf::settings::changed( const uf::stl::string& name ) { return ::users.count( name ) > 0; }

uf::stl::string uf::settings::set( const uf::stl::string& name, const ext::json::Value& value, bool keep ) {
	if ( name.empty() ) return "a setting has a name";
	const auto* setting = uf::settings::find( name );
	if ( setting ) { auto why = ::allowed( *setting, value ); if ( !why.empty() ) return why; }

	ext::json::Value previous = uf::settings::get( name );
	::make( uf::config, name ) = value;
	if ( keep ) {
		if ( value == uf::settings::fallback( name ) ) ::users.erase( name );
		else ::users[name] = value;
		uf::settings::save();
	}
	if ( previous == value ) return "";

	if ( setting ) switch ( setting->apply ) {
		case Apply::VIEW: uf::renderer::states::resized = true; break;
		case Apply::RENDERER: // (before its hook: a hook may ask for another renderer)
			if ( setting->backend.empty() || ( uf::renderer::backend && setting->backend == uf::renderer::backend->name ) ) uf::renderer::restart();
			break;
		default: break;
	}
	::changed( name, value, previous );
	return "";
}

void uf::settings::reset( const uf::stl::string& name ) {
	auto value = uf::settings::fallback( name );
	if ( ext::json::isNull( value ) ) {
		ext::json::Value previous = uf::settings::get( name );
		::users.erase( name ); uf::settings::save();
		::erase( uf::config, name );
		if ( !ext::json::isNull( previous ) ) ::changed( name, value, previous );
		return;
	}
	uf::settings::set( name, value );
}

bool uf::settings::parse( const uf::stl::string& _line, uf::stl::string& name, ext::json::Value& value ) {
	name.clear();
	uf::stl::string line = uf::string::trim( _line );
	if ( line.empty() || line.starts_with( "//" ) || line[0] == '#' ) return false;
	size_t end = 0;
	if ( line[0] == '"' ) {
		end = line.find( '"', 1 );
		if ( end == uf::stl::string::npos ) return false;
		name = line.substr( 1, end - 1 ); ++end;
	} else {
		end = line.find_first_of( " \t" );
		name = line.substr( 0, end );
	}
	if ( end == uf::stl::string::npos ) return false;
	uf::stl::string rest = uf::string::trim( line.substr( end ) );
	if ( rest.empty() ) return false;
	value = ::word( rest );
	return true;
}
uf::stl::string uf::settings::line( const uf::stl::string& name, const ext::json::Value& value ) {
	bool quote = name.find_first_of( " \t\"" ) != uf::stl::string::npos;
	return ( quote ? "\"" + name + "\"" : name ) + " " + ext::json::encode( value );
}
