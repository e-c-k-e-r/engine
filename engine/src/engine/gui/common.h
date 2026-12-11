#pragma once
// what the panels' files share: a definition's values, and drawing in a skin
#include <uf/engine/gui/panel.h>
#include <uf/utils/io/fmt.h>
#include <algorithm>
#include <cmath>

namespace uf {
	namespace gui {
		namespace values {
			inline pod::Vector2f pair( const ext::json::Value& v, const pod::Vector2f& fallback ) {
				if ( v.is_number() ) { const float f = v.get<float>(); return { f, f }; }
				if ( v.is_array() && v.size() >= 2 && v[0].is_number() && v[1].is_number() ) return { v[0].get<float>(), v[1].get<float>() };
				return fallback;
			}
			// left, top, right, bottom: one for all, [ across, down ], or the four
			inline pod::Vector4f edges( const ext::json::Value& v, const pod::Vector4f& fallback ) {
				if ( v.is_number() ) { const float f = v.get<float>(); return { f, f, f, f }; }
				if ( !v.is_array() ) return fallback;
				if ( v.size() == 2 && v[0].is_number() && v[1].is_number() ) return { v[0].get<float>(), v[1].get<float>(), v[0].get<float>(), v[1].get<float>() };
				if ( v.size() == 4 ) return { v[0].get<float>(), v[1].get<float>(), v[2].get<float>(), v[3].get<float>() };
				return fallback;
			}
			inline pod::Vector4f colour( const ext::json::Value& v, const pod::Vector4f& fallback ) {
				if ( !v.is_array() || v.size() < 3 ) return fallback;
				return { v[0].get<float>(), v[1].get<float>(), v[2].get<float>(), v.size() > 3 ? v[3].get<float>() : 1.0f };
			}
			// a point named ("center", "top left", "bottom", ...) or given
			inline pod::Vector2f point( const ext::json::Value& v, const pod::Vector2f& fallback ) {
				if ( !v.is_string() ) return pair( v, fallback );
				const auto s = v.as<uf::stl::string>();
				pod::Vector2f p = { 0.5f, 0.5f };
				if ( s.find( "left" ) != uf::stl::string::npos ) p.x = 0.0f;
				if ( s.find( "right" ) != uf::stl::string::npos ) p.x = 1.0f;
				if ( s.find( "top" ) != uf::stl::string::npos ) p.y = 0.0f;
				if ( s.find( "bottom" ) != uf::stl::string::npos ) p.y = 1.0f;
				return p;
			}
			// a size's: pixels, or "N%" of the parent's inside
			inline void sized( const ext::json::Value& v, float& pixels, float& part ) {
				if ( v.is_number() ) { pixels = v.get<float>(); part = 0.0f; return; }
				if ( !v.is_string() ) return;
				const auto s = v.as<uf::stl::string>();
				if ( !s.empty() && s.back() == '%' ) { part = (float) std::atof( s.c_str() ) / 100.0f; pixels = 0.0f; }
				else { pixels = (float) std::atof( s.c_str() ); part = 0.0f; }
			}
			inline ext::json::Value json( std::initializer_list<float> list ) {
				ext::json::Value v;
				for ( float f : list ) v.emplace_back( f );
				return v;
			}
			inline ext::json::Value sizeJson( float pixels, float part ) {
				ext::json::Value v;
				if ( part != 0.0f && pixels == 0.0f ) v = FMT_FORMAT( "{}%", part * 100.0f );
				else v = pixels;
				return v;
			}
			inline pod::Vector4f tinted( const pod::Vector4f& c, const pod::Vector4f& tint, float alpha ) { return { c.x * tint.x, c.y * tint.y, c.z * tint.z, c.w * tint.w * alpha }; }
			inline bool within( const pod::Vector2f& p, const pod::Vector4f& box ) { return p.x >= box.x && p.y >= box.y && p.x < box.x + box.z && p.y < box.y + box.w; }
			// what two boxes share (w < 0: none cuts, the other is all)
			inline pod::Vector4f intersect( const pod::Vector4f& a, const pod::Vector4f& b ) {
				if ( a.z < 0 ) return b;
				if ( b.z < 0 ) return a;
				const float x0 = std::max( a.x, b.x ), y0 = std::max( a.y, b.y ), x1 = std::min( a.x + a.z, b.x + b.z ), y1 = std::min( a.y + a.w, b.y + b.w );
				return { x0, y0, std::max( 0.0f, x1 - x0 ), std::max( 0.0f, y1 - y0 ) };
			}
			inline void clip( const pod::Vector4f& box ) { if ( box.z >= 0 ) uf::gui::clip( box ); else uf::gui::unclip(); }
		}
		// the keyboard, held by a field (panel.cpp): what is typed from the next frame on is its
		namespace keyboard {
			void take( Panel& panel );
			void give( const Panel& panel ); // back, if it has it
			Panel* holder();
		}
		// drawing in a skin's way (skin.cpp)
		namespace paint {
			void fill( const pod::Vector4f& box, const pod::Vector4f& colour, float radius ); // round corners, or square
			void frame( const pod::Vector4f& box, const pod::Vector4f& colour, float width, float radius ); // an edge round it
			// a bevel's edges, raised (light above and left) or sunken
			void bevel( const Skin& skin, const pod::Vector4f& box, float scale, bool sunken, const pod::Vector4f& tint, float alpha );
			// a control's ground by its state, and its edges: what a button, a tab or a grip is
			void control( const Skin& skin, const pod::Vector4f& box, float scale, bool hovered, bool pressed, bool enabled, const pod::Vector4f& tint, float alpha );
			// what is typed into, checked, slid along: sunken (flat: a hairline round it, unless it is a track)
			void well( const Skin& skin, const pod::Vector4f& box, float scale, const pod::Vector4f& tint, float alpha, bool edged = true );
			void cross( const pod::Vector4f& box, float width, const pod::Vector4f& colour ); // an X in a box (a close box)
			void check( const pod::Vector4f& box, float width, const pod::Vector4f& colour ); // a tick in a box
		}
	}
}
