#include "common.h"
#include <uf/utils/io/file.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/utils/memory/unordered_set.h>

namespace {
	// the skins read, by name; "default" is these defaults until data/skins/default.json is read over them
	uf::stl::unordered_map<uf::stl::string, uf::gui::Skin> skins;
	uf::stl::unordered_set<uf::stl::string> unreadable; // (told once, not read again each frame)
	uf::stl::string current = "default";

	// a skin's colours may be 0 to 1 or 0 to 255 (a scheme's)
	pod::Vector4f colour( const ext::json::Value& v, const pod::Vector4f& fallback ) {
		auto c = uf::gui::values::colour( v, fallback );
		if ( c.x > 1.0f || c.y > 1.0f || c.z > 1.0f || c.w > 1.0f ) c = c / 255.0f;
		return c;
	}
	// a font, or the first of a list that is in data/fonts
	void font( const ext::json::Value& v, uf::stl::string& file, int& face ) {
		uf::stl::vector<uf::stl::string> wanted;
		if ( v.is_string() ) wanted.emplace_back( v.as<uf::stl::string>() );
		else if ( v.is_array() ) { for ( size_t i = 0; i < v.size(); ++i ) if ( v[i].is_string() ) wanted.emplace_back( v[i].as<uf::stl::string>() ); }
		else return;
		for ( const auto& name : wanted ) {
			const int found = uf::gui::font( name );
			if ( found >= 0 ) { file = name; face = found; return; }
		}
		UF_MSG_WARNING( "gui: no font of {} in fonts/, the skin keeps {}", ext::json::encode( v ), file );
	}
	bool load( const uf::stl::string& name, int depth = 0 );
	uf::gui::Skin parse( const ext::json::Value& json, const uf::gui::Skin& given, int depth ) {
		auto base = given;
		if ( json.contains( "base" ) && json["base"].is_string() && depth < 8 ) {
			const auto from = json["base"].as<uf::stl::string>();
			if ( !::skins.count( from ) ) ::load( from, depth + 1 );
			if ( ::skins.count( from ) ) base = ::skins[from];
		}
		return uf::gui::parseSkin( json, base );
	}
	// data/skins/<name>.json, over the defaults (or its base)
	bool load( const uf::stl::string& name, int depth ) {
		const auto filename = uf::io::root + "/skins/" + name + ".json";
		if ( !uf::io::exists( filename ) ) {
			if ( name == "default" ) { ::skins[name] = uf::gui::Skin{}; return true; }
			if ( !::unreadable.count( name ) ) { ::unreadable.insert( name ); UF_MSG_WARNING( "gui: no skin at {}", filename ); }
			return false;
		}
		uf::Serializer json;
		if ( !json.readFromFile( filename ) ) { ::unreadable.insert( name ); return false; }
		auto skin = ::parse( json, uf::gui::Skin{}, depth );
		skin.name = name;
		::skins[name] = skin;
		::unreadable.erase( name );
		return true;
	}
}

uf::gui::Skin uf::gui::parseSkin( const ext::json::Value& json, const Skin& base ) {
	Skin s = base;
	if ( !json.is_object() ) return s;
	if ( json.contains( "name" ) ) s.name = json["name"].as<uf::stl::string>( s.name );
	if ( json.contains( "style" ) ) s.bevel = json["style"].as<uf::stl::string>( "" ) == "bevel";
	if ( json.contains( "colors" ) && json["colors"].is_object() ) {
		const auto& c = json["colors"];
		const std::pair<const char*, pod::Vector4f*> named[] = {
			{ "ground", &s.ground }, { "title", &s.title }, { "accent", &s.accent }, { "text", &s.text }, { "dim", &s.dim }, { "lit", &s.lit },
			{ "button", &s.button }, { "hover", &s.hover }, { "press", &s.press }, { "field", &s.field }, { "selection", &s.selection }, { "chosen", &s.chosen },
			{ "light", &s.light }, { "shade", &s.shade },
		};
		for ( const auto& [ key, value ] : named ) if ( c.contains( key ) ) *value = ::colour( c[key], *value );
		for ( const auto& [ key, value ] : c.items() ) {
			bool known = false;
			for ( const auto& n : named ) known = known || key == n.first;
			if ( !known ) UF_MSG_WARNING( "gui: a skin has no colour `{}`", key );
		}
	}
	if ( json.contains( "font" ) ) ::font( json["font"], s.font, s.face );
	if ( json.contains( "mono" ) ) ::font( json["mono"], s.mono, s.monoFace );
	if ( s.face < 0 ) s.face = uf::gui::font( s.font );
	if ( s.monoFace < 0 ) s.monoFace = uf::gui::font( s.mono );
	const auto number = []( const ext::json::Value& j, const char* key, float& out ) { if ( j.contains( key ) && j[key].is_number() ) out = j[key].get<float>(); };
	number( json, "size", s.size );
	number( json, "pad", s.pad );
	number( json, "edge", s.edge );
	number( json, "bar", s.bar );
	if ( json.contains( "round" ) && json["round"].is_number() ) s.round = s.roundControl = json["round"].get<float>();
	else if ( json.contains( "round" ) && json["round"].is_object() ) { number( json["round"], "panel", s.round ); number( json["round"], "control", s.roundControl ); }
	return s;
}

const uf::gui::Skin& uf::gui::skin() { return uf::gui::skin( ::current ); }
const uf::gui::Skin& uf::gui::skin( const uf::stl::string& name ) {
	const auto& wanted = name.empty() ? ::current : name;
	auto it = ::skins.find( wanted );
	if ( it != ::skins.end() ) return it->second;
	if ( !::unreadable.count( wanted ) && ::load( wanted ) ) return ::skins[wanted];
	if ( wanted != ::current ) return uf::gui::skin();
	if ( !::skins.count( "default" ) ) ::load( "default" );
	return ::skins["default"];
}
bool uf::gui::useSkin( const uf::stl::string& name ) {
	::unreadable.erase( name );
	if ( !::load( name ) ) return false;
	::current = name;
	return true;
}
uf::stl::vector<uf::stl::string> uf::gui::skins() {
	uf::stl::vector<uf::stl::string> names;
	for ( const auto& [ name, _ ] : ::skins ) names.emplace_back( name );
	std::sort( names.begin(), names.end() );
	return names;
}
const uf::gui::Skin& uf::gui::skinOf( const Panel& panel ) {
	for ( const Panel* p = &panel; p; p = p->parent ) if ( !p->skin.empty() ) return uf::gui::skin( p->skin );
	return uf::gui::skin();
}

// drawing
void uf::gui::paint::fill( const pod::Vector4f& box, const pod::Vector4f& colour, float radius ) {
	if ( radius > 0.0f ) uf::gui::rounded( box, colour, radius );
	else uf::gui::rect( box, colour );
}
void uf::gui::paint::frame( const pod::Vector4f& box, const pod::Vector4f& c, float e, float radius ) {
	if ( radius > 0.0f ) { uf::gui::rounded( box, c, radius, e ); return; }
	uf::gui::rect( { box.x, box.y, box.z, e }, c );
	uf::gui::rect( { box.x, box.y + box.w - e, box.z, e }, c );
	uf::gui::rect( { box.x, box.y + e, e, box.w - e * 2 }, c );
	uf::gui::rect( { box.x + box.z - e, box.y + e, e, box.w - e * 2 }, c );
}
void uf::gui::paint::bevel( const Skin& skin, const pod::Vector4f& box, float scale, bool sunken, const pod::Vector4f& tint, float alpha ) {
	const float e = std::max( 1.0f, skin.edge * scale );
	const auto top = uf::gui::values::tinted( sunken ? skin.shade : skin.light, tint, alpha ), bottom = uf::gui::values::tinted( sunken ? skin.light : skin.shade, tint, alpha );
	uf::gui::rect( { box.x, box.y, box.z - e, e }, top );
	uf::gui::rect( { box.x, box.y + e, e, box.w - e * 2 }, top );
	uf::gui::rect( { box.x, box.y + box.w - e, box.z, e }, bottom );
	uf::gui::rect( { box.x + box.z - e, box.y, e, box.w - e }, bottom );
}
void uf::gui::paint::control( const Skin& skin, const pod::Vector4f& box, float scale, bool hovered, bool pressed, bool enabled, const pod::Vector4f& tint, float alpha ) {
	const auto& g = !enabled ? skin.button : pressed && hovered ? skin.press : hovered ? skin.hover : skin.button;
	fill( box, uf::gui::values::tinted( g, tint, alpha ), skin.roundControl * scale );
	if ( skin.bevel ) bevel( skin, box, scale, pressed && hovered, tint, alpha );
}
void uf::gui::paint::well( const Skin& skin, const pod::Vector4f& box, float scale, const pod::Vector4f& tint, float alpha, bool edged ) {
	fill( box, uf::gui::values::tinted( skin.field, tint, alpha ), skin.roundControl * scale );
	if ( skin.bevel ) bevel( skin, box, scale, true, tint, alpha );
	else if ( edged ) frame( box, uf::gui::values::tinted( skin.hover, tint, alpha ), std::max( 1.0f, scale ), skin.roundControl * scale );
}
void uf::gui::paint::cross( const pod::Vector4f& b, float width, const pod::Vector4f& c ) {
	uf::gui::line( { b.x, b.y }, { b.x + b.z, b.y + b.w }, width, c );
	uf::gui::line( { b.x + b.z, b.y }, { b.x, b.y + b.w }, width, c );
}
void uf::gui::paint::check( const pod::Vector4f& b, float width, const pod::Vector4f& c ) {
	const pod::Vector2f a = { b.x, b.y + b.w * 0.55f }, m = { b.x + b.z * 0.38f, b.y + b.w * 0.9f }, z = { b.x + b.z, b.y + b.w * 0.1f };
	uf::gui::line( a, m, width, c );
	uf::gui::line( m, z, width, c );
}
