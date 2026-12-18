#pragma once

#include <uf/config.h>
#include <uf/utils/memory/string.h>
#include <uf/utils/memory/vector.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/utils/math/vector.h>

#include <cstring>
#include <functional>
#include <initializer_list>
#include <type_traits>
#include <utility>

namespace uf { class Entity; }

// a struct's properties: each of its fields as it is said on disk (its JSON path), what it may be, and what a change of it makes again.
// The struct is what is true while running; JSON is where it is kept: read in by load, written out by save (only what differs from the struct's defaults)
//
//	const uf::property::Table& Metadata::properties() {
//		using Self = Metadata;
//		static const auto table = uf::property::table<Self>( "light", {
//			UF_PROPERTY( power, "light.power", "how bright" ).min( 0 ),
//			UF_PROPERTY( type, "light.type", "what it is" ).named( { { "point", 1 }, { "spot", 2 }, { "directional", 4 } } ).effects( MAP ),
//			UF_PROPERTY( renderer.mode, "system.renderer.mode", "when its shadow map is drawn" ).among( { "in-range", "round robin", "once" } ),
//		} );
//		return table;
//	}
#define UF_PROPERTY( member, ... ) uf::property::field<Self>( []( Self& self ) -> decltype(auto) { return ( self.member ); }, __VA_ARGS__ )

namespace uf {
	namespace property {
		enum class Kind : uint8_t { BOOL, INT, UINT, FLOAT, STRING, VECTOR, LIST, OTHER };

		// how a C++ type is read from JSON, written to it, and compared
		struct Codec {
			Kind kind = Kind::OTHER;
			const char* type = ""; // what the inspector shows it as: "float", "vec3", "list<float>", ...
			bool (*read)( void* field, const ext::json::Value& json ) = nullptr; // false: the JSON is not one (the field is kept)
			void (*write)( const void* field, ext::json::Value& json ) = nullptr;
			bool (*equal)( const void* a, const void* b ) = nullptr;
			// a set's read (not a load's): a null, or a vector's null, is the fallback's (its default's), so what was written is read back as it was, one not said too
			// (none: as read)
			bool (*assign)( void* field, const void* fallback, const ext::json::Value& json ) = nullptr;
		};
		template<typename T, typename = void> struct CodecOf; // specialized below for what can be a property
		template<typename T> const Codec& codecOf() { static const Codec codec = CodecOf<T>::make(); return codec; }
		inline void emptyList( ext::json::Value& json ) { static_cast<ext::json::base_value&>( json ) = ext::json::base_value::array(); } // ([] when it has none, not null)
		// a set's read of what is copied whole: a null is the fallback's
		template<typename T> bool assignWhole( void* f, const void* fallback, const ext::json::Value& j ) {
			if ( !j.is_null() ) return codecOf<T>().read( f, j );
			*(T*) f = *(const T*) fallback;
			return true;
		}

		// a number said by a name (an enum kept as a number: a light's type, point 1, spot 2, directional 4)
		struct Name { const char* name; int64_t value; };

		struct UF_API Property {
			uf::stl::string name; // its path, dotted: "light.power"
			uf::stl::vector<uf::stl::string> path; // { "light", "power" }
			uf::stl::string description;
			uint32_t changes = 0; // what a change of it makes again: bits its owner says (see changed)
			ext::json::Value values; // what it may be, as a setting's: [ ... ] one of them, { "min", "max" } a number between, null anything
			uf::stl::vector<Name> names;
			uf::stl::vector<uf::stl::string> formerly; // older names of it (dotted), what a file may say it by: read where its own is not said, taken out where it is written
			const Codec* codec = nullptr;
			void* (*address)( void* object ) = nullptr; // the field, of an object of its table's struct

			Property() = default;
			Property( const char* name, const char* description );

			Property& effects( uint32_t bits ) { changes |= bits; return *this; }
			Property& min( double );
			Property& max( double );
			Property& range( double min, double max ) { return this->min( min ).max( max ); }
			Property& among( std::initializer_list<const char*> choices );
			Property& among( const ext::json::Value& choices ); // (any JSON: true, false or "auto")
			Property& named( std::initializer_list<Name> );
			Property& was( const char* older ) { formerly.emplace_back( older ); return *this; }
			bool called( const uf::stl::string& ) const; // its name, or one it was

			void* in( void* object ) const { return address( object ); }
			const void* in( const void* object ) const { return address( const_cast<void*>( object ) ); }
		};

		struct UF_API Table {
			uf::stl::string name;
			uf::stl::vector<Property> properties;
			const void* defaults = nullptr; // a struct as it is made: what save leaves out

			const Property* find( const uf::stl::string& name ) const;
		};

		// a field of a struct by a function that gives it (UF_PROPERTY makes one of a member's name, nested ones too)
		template<typename C, typename Get>
		Property field( Get, const char* name, const char* description = "" ) {
			using T = std::remove_cvref_t<decltype( Get{}( std::declval<C&>() ) )>;
			Property property( name, description );
			property.codec = &codecOf<T>();
			property.address = []( void* object ) -> void* { return (void*) &Get{}( *(C*) object ); };
			return property;
		}
		template<typename C>
		Table table( const char* name, std::initializer_list<Property> properties ) {
			static const C defaults{};
			Table t;
			t.name = name;
			t.properties.assign( properties.begin(), properties.end() );
			t.defaults = &defaults;
			return t;
		}

		// what the JSON says of an object, each property it has (one it does not say keeps what it is); `changed` is told of each that is not what it was
		void UF_API load( const Table&, void* object, const ext::json::Value& json, const std::function<void(const Property&)>& changed = {} );
		// what differs from the defaults, written into `json` at their paths; one that is its default is taken out of it (what else it has is kept). With `all`, every one is written
		void UF_API save( const Table&, const void* object, ext::json::Value& json, bool all = false );
		// what differs from `base` (another of its struct: what `json` was read as), written into `json` at their paths; the rest of it left as it says
		void UF_API saveChanges( const Table&, const void* object, const void* base, ext::json::Value& json );
		// what the JSON says of an object as all of it: one it does not say (or says as nothing it can be) is its default; `changed` is told of each that is not what it was
		void UF_API reload( const Table&, void* object, const ext::json::Value& json, const std::function<void(const Property&)>& changed = {} );
		// each of `from`'s (another of its struct) into `into`; `changed` is told of each that was not the same
		void UF_API copy( const Table&, void* into, const void* from, const std::function<void(const Property&)>& changed = {} );
		// its properties under a prefix, named past it ("light.power" under "light": power): a table of that part of its struct, the same fields
		Table UF_API under( const Table&, const uf::stl::string& prefix, const uf::stl::string& name );
		// one as JSON (by its name when it is named), null when the table has none of that name
		ext::json::Value UF_API get( const Table&, const void* object, const uf::stl::string& name );
		// "" or why not (no such property, not one of its kind, not among its values or out of its range); `which` is what was set, for its effects.
		// A null (a vector's null) is its default's: what get said of one is set back as it was (an undo's), one not said too
		uf::stl::string UF_API set( const Table&, void* object, const uf::stl::string& name, const ext::json::Value& value, const Property** which = nullptr );
		bool UF_API isDefault( const Table&, const void* object, const Property& );
		// its default as JSON, as get says it (null: the table has no defaults)
		ext::json::Value UF_API fallback( const Table&, const Property& );

		// the same of a struct that says its own table (`static const uf::property::Table& properties()`)
		template<typename C> concept Described = requires { C::properties(); };
		template<Described C> void load( C& object, const ext::json::Value& json ) { load( C::properties(), &object, json ); }
		template<Described C> void save( const C& object, ext::json::Value& json, bool all = false ) { save( C::properties(), &object, json, all ); }
		template<Described C> ext::json::Value get( const C& object, const uf::stl::string& name ) { return get( C::properties(), &object, name ); }
		template<Described C> uf::stl::string set( C& object, const uf::stl::string& name, const ext::json::Value& value, const Property** which = nullptr ) { return set( C::properties(), &object, name, value, which ); }

		// an entity's: the tables of its components (a behavior's metadata says its table with bind, see uf/engine/property/entity.h), and what a change of one makes again
		struct UF_API Binding {
			const Table* table = nullptr;
			void* (*of)( uf::Entity& ) = nullptr; // its component of an entity, or none
			void (*changed)( uf::Entity&, const Property& ) = nullptr;
		};
		void UF_API bind( const Binding& );
		struct Bound { const Binding* binding = nullptr; void* object = nullptr; const Property* property = nullptr; };
		// the tables an entity has (its components that have one)
		uf::stl::vector<Bound> UF_API of( uf::Entity& );
		// the one of that name an entity has (none: binding NULL)
		Bound UF_API find( uf::Entity&, const uf::stl::string& name );
		ext::json::Value UF_API get( uf::Entity&, const uf::stl::string& name );
		// "" or why not; what was set is made again by its component's `changed`
		uf::stl::string UF_API set( uf::Entity&, const uf::stl::string& name, const ext::json::Value& value );

		// a number that is not said: a NaN (a body's gravity that is the world's), told by its bits (-ffast-math, the Dreamcast's, takes x != x for false)
		template<typename T> bool unsaid( const T& x ) {
			if constexpr ( std::is_same_v<T, float> ) { uint32_t bits; std::memcpy( &bits, &x, sizeof bits ); return ( bits & 0x7FFFFFFFu ) > 0x7F800000u; }
			else if constexpr ( std::is_same_v<T, double> ) { uint64_t bits; std::memcpy( &bits, &x, sizeof bits ); return ( bits & 0x7FFFFFFFFFFFFFFFull ) > 0x7FF0000000000000ull; }
			else return false;
		}

		// the codecs
		template<> struct CodecOf<bool> {
			static Codec make() { return { Kind::BOOL, "bool",
				[]( void* f, const ext::json::Value& j ) { if ( !j.is_boolean() && !j.is_number() ) return false; *(bool*) f = j.is_boolean() ? j.get<bool>() : j.get<double>() != 0; return true; },
				[]( const void* f, ext::json::Value& j ) { j = *(const bool*) f; },
				[]( const void* a, const void* b ) { return *(const bool*) a == *(const bool*) b; }, &assignWhole<bool> }; }
		};
		template<typename T> struct CodecOf<T, std::enable_if_t<std::is_arithmetic_v<T> && !std::is_same_v<T, bool>>> {
			static Codec make() {
				constexpr Kind kind = std::is_floating_point_v<T> ? Kind::FLOAT : std::is_signed_v<T> ? Kind::INT : Kind::UINT;
				return { kind, std::is_floating_point_v<T> ? "float" : std::is_signed_v<T> ? "int" : "uint",
					[]( void* f, const ext::json::Value& j ) { if ( !j.is_number() && !j.is_boolean() ) return false; *(T*) f = j.is_boolean() ? (T) j.get<bool>() : std::is_floating_point_v<T> ? (T) j.get<double>() : j.is_number_float() ? (T) j.get<double>() : std::is_signed_v<T> ? (T) j.get<int64_t>() : (T) j.get<uint64_t>(); return true; },
					[]( const void* f, ext::json::Value& j ) { if ( unsaid( *(const T*) f ) ) j = ext::json::Value(); else j = *(const T*) f; }, // (one not said: a null)
					[]( const void* a, const void* b ) { return *(const T*) a == *(const T*) b || ( unsaid( *(const T*) a ) && unsaid( *(const T*) b ) ); }, &assignWhole<T> };
			}
		};
		template<typename T> struct CodecOf<T, std::enable_if_t<std::is_enum_v<T>>> {
			using U = std::underlying_type_t<T>;
			static Codec make() { Codec c = CodecOf<U>::make(); return c; } // (an enum is its number: same size, same reads)
		};
		template<> struct CodecOf<uf::stl::string> {
			static Codec make() { return { Kind::STRING, "string",
				[]( void* f, const ext::json::Value& j ) { if ( !j.is_string() ) return false; *(uf::stl::string*) f = j.get<uf::stl::string>(); return true; },
				[]( const void* f, ext::json::Value& j ) { j = *(const uf::stl::string*) f; },
				[]( const void* a, const void* b ) { return *(const uf::stl::string*) a == *(const uf::stl::string*) b; }, &assignWhole<uf::stl::string> }; }
		};
		template<typename T, size_t N> struct CodecOf<pod::Vector<T,N>> {
			static Codec make() {
				static const char* types[] = { "vec0", "vec1", "vec2", "vec3", "vec4" };
				return { Kind::VECTOR, N <= 4 ? types[N] : "vec",
					[]( void* f, const ext::json::Value& j ) { // (fewer said keep the rest: an ambient of three is an RGBA's colour; a null keeps its own, a camera's limits [ null, -1, null ])
						if ( !j.is_array() || j.empty() ) return false;
						const size_t n = std::min<size_t>( N, j.size() );
						for ( size_t i = 0; i < n; ++i ) if ( !j[i].is_number() && !j[i].is_boolean() && !j[i].is_null() ) return false;
						auto& v = *(pod::Vector<T,N>*) f;
						for ( size_t i = 0; i < n; ++i ) if ( !j[i].is_null() ) v[i] = j[i].is_boolean() ? (T) j[i].template get<bool>() : (T) j[i].template get<double>();
						return true;
					},
					// (one not said, a body's gravity that is the world's: written as a null, and the same as another)
					[]( const void* f, ext::json::Value& j ) { const auto& v = *(const pod::Vector<T,N>*) f; emptyList( j ); for ( size_t i = 0; i < N; ++i ) { if ( unsaid( v[i] ) ) j.emplace_back(); else j.emplace_back( v[i] ); } },
					[]( const void* a, const void* b ) { const auto& x = *(const pod::Vector<T,N>*) a; const auto& y = *(const pod::Vector<T,N>*) b; for ( size_t i = 0; i < N; ++i ) if ( !( x[i] == y[i] ) && !( unsaid( x[i] ) && unsaid( y[i] ) ) ) return false; return true; },
					// (a null the fallback's: a body's gravity written [ null, null, null ] is the world's again)
					[]( void* f, const void* fallback, const ext::json::Value& j ) {
						if ( j.is_null() ) { *(pod::Vector<T,N>*) f = *(const pod::Vector<T,N>*) fallback; return true; }
						if ( !codecOf<pod::Vector<T,N>>().read( f, j ) ) return false;
						for ( size_t i = 0; i < std::min<size_t>( N, j.size() ); ++i ) if ( j[i].is_null() ) ( *(pod::Vector<T,N>*) f )[i] = ( *(const pod::Vector<T,N>*) fallback )[i];
						return true;
					} };
			}
		};
		// on, off, or left to what it is used by ("auto": as the renderer can, as the files beside it say): true, false or "auto"
		enum class Toggle : uint8_t { OFF, ON, AUTO };
		template<> struct CodecOf<Toggle> {
			static Codec make() { return { Kind::OTHER, "bool or auto",
				[]( void* f, const ext::json::Value& j ) {
					if ( j.is_string() ) { if ( j.get<uf::stl::string>() != "auto" ) return false; *(Toggle*) f = Toggle::AUTO; return true; }
					if ( !j.is_boolean() && !j.is_number() ) return false;
					*(Toggle*) f = ( j.is_boolean() ? j.get<bool>() : j.get<double>() != 0 ) ? Toggle::ON : Toggle::OFF;
					return true;
				},
				[]( const void* f, ext::json::Value& j ) { const Toggle v = *(const Toggle*) f; if ( v == Toggle::AUTO ) j = "auto"; else j = v == Toggle::ON; },
				[]( const void* a, const void* b ) { return *(const Toggle*) a == *(const Toggle*) b; }, &assignWhole<Toggle> }; }
		};
		// what is not a value but a description (a post stack, a list of passes): kept as it is said
		template<> struct CodecOf<ext::json::Value> {
			static Codec make() { return { Kind::OTHER, "json",
				[]( void* f, const ext::json::Value& j ) { *(ext::json::Value*) f = j; return true; },
				[]( const void* f, ext::json::Value& j ) { j = *(const ext::json::Value*) f; },
				[]( const void* a, const void* b ) { return (const ext::json::base_value&) *(const ext::json::Value*) a == (const ext::json::base_value&) *(const ext::json::Value*) b; } }; }
		};
		// a list: a C array (every element said) or a vector (as long as it says)
		template<typename T, size_t N> struct CodecOf<T[N]> {
			static Codec make() { return { Kind::LIST, "list",
				[]( void* f, const ext::json::Value& j ) {
					if ( !j.is_array() || j.size() != N ) return false;
					T read[N]; for ( size_t i = 0; i < N; ++i ) { read[i] = ( (T*) f )[i]; if ( !codecOf<T>().read( &read[i], j[i] ) ) return false; }
					for ( size_t i = 0; i < N; ++i ) ( (T*) f )[i] = read[i];
					return true;
				},
				[]( const void* f, ext::json::Value& j ) { emptyList( j ); for ( size_t i = 0; i < N; ++i ) codecOf<T>().write( &( (const T*) f )[i], j.emplace_back() ); },
				[]( const void* a, const void* b ) { for ( size_t i = 0; i < N; ++i ) if ( !codecOf<T>().equal( &( (const T*) a )[i], &( (const T*) b )[i] ) ) return false; return true; },
				[]( void* f, const void* fallback, const ext::json::Value& j ) { if ( !j.is_null() ) return codecOf<T[N]>().read( f, j ); for ( size_t i = 0; i < N; ++i ) ( (T*) f )[i] = ( (const T*) fallback )[i]; return true; } }; }
		};
		template<typename T> struct CodecOf<uf::stl::vector<T>> {
			static Codec make() { return { Kind::LIST, "list",
				[]( void* f, const ext::json::Value& j ) {
					if ( !j.is_array() ) return false;
					uf::stl::vector<T> read( j.size() );
					for ( size_t i = 0; i < j.size(); ++i ) if ( !codecOf<T>().read( &read[i], j[i] ) ) return false;
					*(uf::stl::vector<T>*) f = std::move( read );
					return true;
				},
				[]( const void* f, ext::json::Value& j ) { const auto& v = *(const uf::stl::vector<T>*) f; emptyList( j ); for ( const auto& x : v ) codecOf<T>().write( &x, j.emplace_back() ); },
				[]( const void* a, const void* b ) {
					const auto& x = *(const uf::stl::vector<T>*) a; const auto& y = *(const uf::stl::vector<T>*) b;
					if ( x.size() != y.size() ) return false;
					for ( size_t i = 0; i < x.size(); ++i ) if ( !codecOf<T>().equal( &x[i], &y[i] ) ) return false;
					return true;
				}, &assignWhole<uf::stl::vector<T>> }; }
		};
		// a struct that says its own table: an object of its properties, what it does not say kept (a body's media, each a box of water or a ladder)
		template<typename T> struct CodecOf<T, std::enable_if_t<Described<T>>> {
			static Codec make() { return { Kind::OTHER, "object",
				[]( void* f, const ext::json::Value& j ) { if ( !j.is_object() ) return false; load( T::properties(), f, j ); return true; },
				[]( const void* f, ext::json::Value& j ) { j = ext::json::Value(); save( T::properties(), f, j, true ); },
				[]( const void* a, const void* b ) { for ( const auto& property : T::properties().properties ) if ( !property.codec->equal( property.in( a ), property.in( b ) ) ) return false; return true; }, &assignWhole<T> }; }
		};
	}
}
