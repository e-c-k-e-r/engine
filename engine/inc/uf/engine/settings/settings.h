#pragma once

#include <uf/config.h>
#include <uf/utils/memory/string.h>
#include <uf/utils/memory/vector.h>
#include <uf/utils/serialize/serializer.h>
#include <functional>

namespace uf {
	// the settings: realms laid over each other into uf::config: what ships (configs/*.json; a Dreamcast disc's own replace the files of their names), the user's (configs/user.cfg), then the launch's (`--name=value`, never kept)
	// a setting's name is its path in uf::config ("engine.audio.volumes.sfx"); the registry knows the ones a menu shows: what they may be and how a change takes
	namespace settings {
		enum class Apply : uint8_t {
			LIVE,     // at once (its hook)
			VIEW,     // the render modes are made again
			RENDERER, // the renderer is made again (uf::renderer::restart)
			LAUNCH,   // at the next launch
		};
		struct UF_API Setting {
			uf::stl::string name;
			uf::stl::string description;
			Apply apply = Apply::LIVE;
			ext::json::Value values; // what it may be: [ ... ] one of them, { "min", "max" } a number between, null anything
			uf::stl::string backend; // a backend's own (engine.ext.<backend>): RENDERER restarts only when that one draws
		};

		extern UF_API uf::stl::string directory; // data://configs/
		extern UF_API uf::stl::string user; // data://configs/user.cfg ("": not kept)

		// objects are merged key by key, the rest replaced
		void UF_API overlay( ext::json::Value& into, const ext::json::Value& from );
		// what ships: configs/*.json in name order, each a part of the one tree (rooted as uf::config is)
		uf::Serializer UF_API shipped();
		// uf::config: what ships, then the user's
		void UF_API load();
		// the user's, as `name value` lines
		bool UF_API save();

		// `changed` is bound to its hook (`settings:<name>`, payload { name, value, previous }), and let go when it is declared again or undeclared
		void UF_API declare( const Setting&, const std::function<void(ext::json::Value&)>& changed = {} );
		void UF_API undeclare( const uf::stl::string& name );
		const Setting* UF_API find( const uf::stl::string& name );
		uf::stl::vector<const Setting*> UF_API declared();

		// what it is now, and without the user's (null: none)
		ext::json::Value UF_API get( const uf::stl::string& name );
		ext::json::Value UF_API fallback( const uf::stl::string& name );
		// "" or why not: written into uf::config, kept as the user's (saved) if `keep`, and its hook called (`settings:<name>`, payload { name, value, previous }; then `settings:Changed`)
		uf::stl::string UF_API set( const uf::stl::string& name, const ext::json::Value& value, bool keep = true );
		void UF_API reset( const uf::stl::string& name );
		bool UF_API changed( const uf::stl::string& name ); // the user's

		// a line of user.cfg: `name value`, the name quoted if it has a space, the value JSON or else a word
		bool UF_API parse( const uf::stl::string& line, uf::stl::string& name, ext::json::Value& value );
		uf::stl::string UF_API line( const uf::stl::string& name, const ext::json::Value& value );
	}
}
