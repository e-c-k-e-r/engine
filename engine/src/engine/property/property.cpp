#include <uf/engine/property/property.h>
#include <uf/utils/string/ext.h>
#include <uf/utils/io/fmt.h>

#include <cctype>
#include <cstring>

namespace {
	// what is at a path, without making what is not there (a JSON read of a missing key makes it)
	const ext::json::Value* at( const ext::json::Value& json, const uf::stl::vector<uf::stl::string>& path ) {
		const ext::json::Value* v = &json;
		for ( const auto& key : path ) {
			if ( !v->is_object() || !v->contains( key ) ) return NULL;
			v = (const ext::json::Value*) &( (const ext::json::base_value&) *v )[key];
		}
		return v;
	}
	ext::json::Value& made( ext::json::Value& json, const uf::stl::vector<uf::stl::string>& path ) {
		ext::json::Value* v = &json;
		for ( const auto& key : path ) {
			if ( !v->is_object() ) *v = ext::json::Value();
			v = &(*v)[key];
		}
		return *v;
	}
	// taken out, and what holds it when that leaves it empty (nothing else of its own is lost)
	void erased( ext::json::Value& json, const uf::stl::vector<uf::stl::string>& path, size_t depth = 0 ) {
		if ( !json.is_object() || depth >= path.size() || !json.contains( path[depth] ) ) return;
		auto& base = (ext::json::base_value&) json;
		if ( depth + 1 == path.size() ) { base.erase( path[depth] ); return; }
		auto& child = (ext::json::Value&) base[path[depth]];
		erased( child, path, depth + 1 );
		if ( child.is_object() && child.empty() ) base.erase( path[depth] );
	}
	bool same( const char* a, const uf::stl::string& b ) {
		if ( std::strlen( a ) != b.size() ) return false;
		for ( size_t i = 0; i < b.size(); ++i ) if ( std::tolower( (unsigned char) a[i] ) != std::tolower( (unsigned char) b[i] ) ) return false;
		return true;
	}
	// a named one's number from its name (any case), or what it is when it is a number
	bool unnamed( const uf::property::Property& property, const ext::json::Value& json, ext::json::Value& out ) {
		if ( property.names.empty() || !json.is_string() ) { out = json; return true; }
		const auto name = json.get<uf::stl::string>();
		for ( const auto& n : property.names ) if ( same( n.name, name ) ) { out = n.value; return true; }
		return false;
	}
	bool readInto( const uf::property::Property& property, void* object, const ext::json::Value& json ) {
		ext::json::Value value;
		if ( !unnamed( property, json, value ) ) return false;
		return property.codec->read( property.in( object ), value );
	}
	ext::json::Value written( const uf::property::Property& property, const void* object ) {
		ext::json::Value json;
		property.codec->write( property.in( object ), json );
		if ( !property.names.empty() && json.is_number() ) {
			const int64_t value = json.get<int64_t>();
			for ( const auto& n : property.names ) if ( n.value == value ) { json = n.name; break; }
		}
		return json;
	}
}

uf::property::Property::Property( const char* name, const char* description ) : name( name ), description( description ) {
	path = uf::string::split( this->name, "." );
}
uf::property::Property& uf::property::Property::min( double v ) { if ( !values.is_object() ) values = ext::json::Value(); values["min"] = v; return *this; }
uf::property::Property& uf::property::Property::max( double v ) { if ( !values.is_object() ) values = ext::json::Value(); values["max"] = v; return *this; }
uf::property::Property& uf::property::Property::among( std::initializer_list<const char*> choices ) {
	emptyList( values );
	for ( const char* choice : choices ) values.emplace_back( uf::stl::string( choice ) );
	return *this;
}
uf::property::Property& uf::property::Property::named( std::initializer_list<uf::property::Name> list ) {
	names.assign( list.begin(), list.end() );
	emptyList( values );
	for ( const auto& n : names ) values.emplace_back( uf::stl::string( n.name ) );
	return *this;
}

const uf::property::Property* uf::property::Table::find( const uf::stl::string& name ) const {
	for ( const auto& property : properties ) if ( property.name == name ) return &property;
	return NULL;
}

void uf::property::load( const uf::property::Table& table, void* object, const ext::json::Value& json, const std::function<void(const Property&)>& changed ) {
	for ( const auto& property : table.properties ) {
		const auto* value = ::at( json, property.path );
		if ( !value || value->is_null() ) continue;
		if ( !changed ) { ::readInto( property, object, *value ); continue; }
		const auto was = ::written( property, object );
		if ( ::readInto( property, object, *value ) && ::written( property, object ) != was ) changed( property );
	}
}
void uf::property::save( const uf::property::Table& table, const void* object, ext::json::Value& json, bool all ) {
	for ( const auto& property : table.properties ) {
		if ( !all && isDefault( table, object, property ) ) ::erased( json, property.path );
		else ::made( json, property.path ) = ::written( property, object );
	}
}

namespace {
	uf::stl::vector<uf::property::Binding>& bindings() { static uf::stl::vector<uf::property::Binding> list; return list; }
}
void uf::property::bind( const uf::property::Binding& binding ) {
	for ( auto& b : ::bindings() ) if ( b.table == binding.table ) { b = binding; return; }
	::bindings().emplace_back( binding );
}
uf::stl::vector<uf::property::Bound> uf::property::of( uf::Entity& entity ) {
	uf::stl::vector<Bound> out;
	for ( const auto& b : ::bindings() ) if ( void* object = b.of( entity ) ) out.push_back( { &b, object, NULL } );
	return out;
}
uf::property::Bound uf::property::find( uf::Entity& entity, const uf::stl::string& name ) {
	for ( const auto& b : ::bindings() ) {
		const auto* property = b.table->find( name );
		if ( !property ) continue;
		if ( void* object = b.of( entity ) ) return { &b, object, property };
	}
	return {};
}
ext::json::Value uf::property::get( uf::Entity& entity, const uf::stl::string& name ) {
	const auto bound = uf::property::find( entity, name );
	return bound.binding ? ::written( *bound.property, bound.object ) : ext::json::Value();
}
uf::stl::string uf::property::set( uf::Entity& entity, const uf::stl::string& name, const ext::json::Value& value ) {
	const auto bound = uf::property::find( entity, name );
	if ( !bound.binding ) return FMT_FORMAT( "it has no {}", name );
	const Property* which = NULL;
	const auto why = uf::property::set( *bound.binding->table, bound.object, name, value, &which );
	if ( why.empty() && which && bound.binding->changed ) bound.binding->changed( entity, *which );
	return why;
}
bool uf::property::isDefault( const uf::property::Table& table, const void* object, const uf::property::Property& property ) {
	return table.defaults && property.codec->equal( property.in( object ), property.in( table.defaults ) );
}
ext::json::Value uf::property::get( const uf::property::Table& table, const void* object, const uf::stl::string& name ) {
	const auto* property = table.find( name );
	return property ? ::written( *property, object ) : ext::json::Value();
}
uf::stl::string uf::property::set( const uf::property::Table& table, void* object, const uf::stl::string& name, const ext::json::Value& value, const uf::property::Property** which ) {
	if ( which ) *which = NULL;
	const auto* property = table.find( name );
	if ( !property ) return FMT_FORMAT( "{} has no {}", table.name, name );
	// what it may be: one of its values (by name), or a number within its range
	const auto& values = property->values;
	if ( values.is_array() && ( property->names.empty() || value.is_string() ) ) {
		ext::json::Value v;
		if ( !::unnamed( *property, value, v ) ) return FMT_FORMAT( "{} is not one of {}", ext::json::encode( value ), ext::json::encode( values ) );
	}
	if ( values.is_array() && property->names.empty() ) {
		bool among = false;
		for ( size_t i = 0; i < values.size() && !among; ++i ) among = ( (const ext::json::base_value&) values )[i] == (const ext::json::base_value&) value;
		if ( !among ) return FMT_FORMAT( "{} is not one of {}", ext::json::encode( value ), ext::json::encode( values ) );
	}
	if ( values.is_object() && value.is_number() ) {
		const double v = value.get<double>();
		if ( values.contains( "min" ) && v < values["min"].as<double>() ) return FMT_FORMAT( "{} is less than {}", v, values["min"].as<double>() );
		if ( values.contains( "max" ) && v > values["max"].as<double>() ) return FMT_FORMAT( "{} is more than {}", v, values["max"].as<double>() );
	}
	if ( !::readInto( *property, object, value ) ) return FMT_FORMAT( "{} is not a {} ({})", ext::json::encode( value ), property->codec->type, property->name );
	if ( which ) *which = property;
	return "";
}
