#pragma once

#include <uf/utils/resolvable/resolvable.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/utils/string/ext.h>
#include <functional>

namespace uf {
	class UF_API Entity;

	namespace asset {
		enum Type {
			UNKNOWN,
			IMAGE,
			AUDIO,
			LUA,
			JSON,
			GRAPH,
		};

		struct UF_API Payload {
			uf::asset::Type type = {};
			uf::stl::string filename = "";
			uf::stl::string mime = "";
			uf::stl::string hash = "";
			uf::stl::string uri = "";
			uf::stl::string selector = ""; // what of the file it is (`uri#selector`: a part an importer reads alone), "": all of it

			bool initialize = true;
			bool async = true;
			bool asComponent = false;
			bool placed = false; // (a file its entity's description lists as a child: what it makes has an identity, its file)

			uf::Serializer metadata;

			pod::Resolvable<uf::Entity> object;
		};
	}
}