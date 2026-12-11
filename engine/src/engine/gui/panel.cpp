#include "common.h"
#include <uf/utils/time/time.h>
#include <uf/utils/io/inputs.h>
#include <uf/utils/window/window.h>
#include <uf/utils/window/payloads.h>
#include <uf/utils/hook/hook.h>
#include <uf/ext/imgui/imgui.h>

#include <mutex>

namespace {
	namespace v = uf::gui::values;
	uint32_t made = 0;
	uf::stl::unordered_map<uint32_t, uf::gui::Panel*> byId;
	std::mutex rootsMutex;
	uf::stl::vector<uf::gui::Root*> attached;

	// the size a panel takes in a box it is put in where it says nothing: what it holds needs (`fit`), or all of it
	pod::Vector2f sizeIn( const uf::gui::Panel& p, const pod::Vector2f& inside ) {
		const bool saysW = p.size.x != 0.0f || p.part.x != 0.0f, saysH = p.size.y != 0.0f || p.part.y != 0.0f;
		pod::Vector2f s = { p.size.x + p.part.x * inside.x, p.size.y + p.part.y * inside.y };
		const float padW = p.padding.x + p.padding.z, padH = p.padding.y + p.padding.w;
		if ( p.aspect > 0.0f && saysW != saysH ) return saysW ? pod::Vector2f{ s.x, s.x / p.aspect } : pod::Vector2f{ s.y * p.aspect, s.y };
		if ( !saysW ) s.x = p.fit ? p.measure( 0.0f ).x + padW : inside.x;
		if ( !saysH ) s.y = p.fit ? p.measure( std::max( 0.0f, s.x - padW ) ).y + padH : inside.y;
		return s;
	}
	// along an edge, the size across it is given: the other is the panel's, or what it holds needs
	float heightAt( const uf::gui::Panel& p, float width, float insideH ) {
		if ( p.size.y != 0.0f || p.part.y != 0.0f ) return p.size.y + p.part.y * insideH;
		if ( p.aspect > 0.0f ) return width / p.aspect;
		return p.measure( std::max( 0.0f, width - p.padding.x - p.padding.z ) ).y + p.padding.y + p.padding.w;
	}
	float widthAt( const uf::gui::Panel& p, float insideW, float height = 0.0f ) {
		if ( p.size.x != 0.0f || p.part.x != 0.0f ) return p.size.x + p.part.x * insideW;
		if ( p.aspect > 0.0f && height > 0.0f ) return height * p.aspect;
		return p.measure( 0.0f ).x + p.padding.x + p.padding.z;
	}
	void place( uf::gui::Panel& p, const pod::Vector4f& box ) {
		p.box = box;
		p.arrange();
		const auto& skin = uf::gui::skinOf( p );
		pod::Vector4f inside = p.inner( skin, box );
		// (taller than it, its children are laid out in all they need, moved up by how far it is scrolled, beside a bar)
		if ( p.scroll ) {
			p.content = p.measureChildren( inside.z ).y;
			if ( p.content > inside.w + 0.5f ) { inside.z = std::max( 0.0f, inside.z - skin.bar ); p.content = p.measureChildren( inside.z ).y; }
			p.scrolled = std::clamp( p.scrolled, 0.0f, std::max( 0.0f, p.content - inside.w ) );
		}
		p.view = inside;
		if ( p.scroll ) inside = { inside.x, inside.y - p.scrolled, inside.z, std::max( inside.w, p.content ) };
		pod::Vector4f rest = inside;
		float x = inside.x, y = inside.y, row = 0.0f; // a flow's
		uf::stl::vector<uf::gui::Panel*> fills;
		for ( auto* c : p.children ) {
			if ( !c->visible ) continue;
			const auto& m = c->margin;
			const float mw = m.x + m.z, mh = m.y + m.w;
			if ( p.flow && c->dock == uf::gui::Dock::NONE ) {
				const auto s = sizeIn( *c, { inside.z, inside.w } );
				if ( x > inside.x && x + s.x + mw > inside.x + inside.z ) { x = inside.x; y += row + p.spacing; row = 0.0f; }
				place( *c, { x + m.x, y + m.y, s.x, s.y } );
				x += s.x + mw + p.spacing; row = std::max( row, s.y + mh );
				continue;
			}
			switch ( c->dock ) {
				case uf::gui::Dock::NONE: {
					const auto s = sizeIn( *c, { inside.z, inside.w } );
					place( *c, { inside.x + c->anchor.x * inside.z + c->position.x - c->pivot.x * s.x, inside.y + c->anchor.y * inside.w + c->position.y - c->pivot.y * s.y, s.x, s.y } );
				} break;
				case uf::gui::Dock::TOP:
				case uf::gui::Dock::BOTTOM: {
					const float w = std::max( 0.0f, rest.z - mw ), h = heightAt( *c, w, inside.w );
					const float at = c->dock == uf::gui::Dock::TOP ? rest.y + m.y : rest.y + rest.w - m.w - h;
					place( *c, { rest.x + m.x, at, w, h } );
					if ( c->dock == uf::gui::Dock::TOP ) rest.y += h + mh;
					rest.w = std::max( 0.0f, rest.w - h - mh );
				} break;
				case uf::gui::Dock::LEFT:
				case uf::gui::Dock::RIGHT: {
					const float h = std::max( 0.0f, rest.w - mh ), w = widthAt( *c, inside.z, h );
					const float at = c->dock == uf::gui::Dock::LEFT ? rest.x + m.x : rest.x + rest.z - m.z - w;
					place( *c, { at, rest.y + m.y, w, h } );
					if ( c->dock == uf::gui::Dock::LEFT ) rest.x += w + mw;
					rest.z = std::max( 0.0f, rest.z - w - mw );
				} break;
				case uf::gui::Dock::FILL: fills.emplace_back( c ); break;
			}
		}
		// (what fills takes what the edges left)
		for ( auto* c : fills ) {
			const auto& m = c->margin;
			place( *c, { rest.x + m.x, rest.y + m.y, std::max( 0.0f, rest.z - m.x - m.z ), std::max( 0.0f, rest.w - m.y - m.w ) } );
		}
	}

	// drawing, with what is scaled about a pivot (a point maps to point * s + o), what is cut, and the skin
	struct Pen { float s = 1.0f; pod::Vector2f o = {}; float alpha = 1.0f; pod::Vector4f clip = { 0, 0, -1, -1 }; const uf::gui::Skin* skin = NULL; };
	bool cursorShown = true;
	void draw( uf::gui::Panel& p, Pen pen ) {
		if ( !p.visible || ( p.control && ::cursorShown ) ) { p.drawn = {}; return; }
		if ( p.scale != 1.0f ) {
			const pod::Vector2f c = { p.box.x + p.pivot.x * p.box.z, p.box.y + p.pivot.y * p.box.w }; // (the pen's space)
			pen.o = pen.o + c * pen.s * ( 1.0f - p.scale ); // c' = c * s + o stays where it is
			pen.s *= p.scale;
		}
		pen.alpha *= p.alpha;
		if ( !pen.skin || !p.skin.empty() ) pen.skin = &uf::gui::skinOf( p );
		p.drawn = { p.box.x * pen.s + pen.o.x, p.box.y * pen.s + pen.o.y, p.box.z * pen.s, p.box.w * pen.s };
		if ( pen.alpha <= 0.0f ) { p.drawn.z = p.drawn.w = 0.0f; return; }
		v::clip( pen.clip );
		p.draw( *pen.skin, p.drawn, pen.alpha, pen.s );
		const auto outer = pen.clip;
		if ( p.clip || p.scroll ) pen.clip = v::intersect( pen.clip, p.scroll ? p.toDrawn( p.view ) : p.drawn );
		for ( auto* c : p.children ) { v::clip( pen.clip ); ::draw( *c, pen ); }
		v::clip( outer );
		p.drawOver( *pen.skin, p.drawn, pen.alpha, pen.s );
		uf::gui::unclip();
	}
	void collect( uf::gui::Panel& p, uf::stl::vector<uf::gui::Panel*>& out ) {
		if ( !p.visible ) return;
		if ( p.focusable() ) out.emplace_back( &p );
		for ( auto* c : p.children ) collect( *c, out );
	}

	// animations of a panel's properties
	struct Tween {
		uint32_t id = 0;
		uf::stl::string key;
		uf::stl::vector<float> from, to;
		bool number = false; // the value is one, not an array
		float t = 0.0f, seconds = 0.0f;
		bool smooth = true;
		std::function<void()> done;
	};
	uf::stl::vector<Tween> tweens;
	void numbers( const ext::json::Value& v, uf::stl::vector<float>& out ) {
		if ( v.is_number() ) out.emplace_back( v.get<float>() );
		else if ( v.is_boolean() ) out.emplace_back( v.get<bool>() ? 1.0f : 0.0f );
		else if ( v.is_array() ) for ( size_t i = 0; i < v.size(); ++i ) numbers( v[i], out );
	}
	void stepTweens( float dt ) {
		uf::stl::vector<std::function<void()>> finished;
		for ( size_t i = 0; i < ::tweens.size(); ) {
			auto& tween = ::tweens[i];
			auto* panel = uf::gui::find( tween.id );
			if ( !panel ) { ::tweens.erase( ::tweens.begin() + i ); continue; }
			tween.t += dt;
			float f = tween.seconds > 0.0f ? std::min( 1.0f, tween.t / tween.seconds ) : 1.0f;
			if ( tween.smooth ) f = f * f * ( 3.0f - 2.0f * f );
			ext::json::Value value;
			if ( tween.number ) value = tween.from[0] + ( tween.to[0] - tween.from[0] ) * f;
			else for ( size_t k = 0; k < tween.to.size(); ++k ) value.emplace_back( tween.from[k] + ( tween.to[k] - tween.from[k] ) * f );
			panel->set( tween.key, value );
			if ( tween.t >= tween.seconds ) {
				if ( tween.done ) finished.emplace_back( tween.done );
				::tweens.erase( ::tweens.begin() + i );
				continue;
			}
			++i;
		}
		for ( auto& done : finished ) done();
	}

	// the mouse: where it is in Gui pixels, and whether the Gui may have it
	bool listening = false;
	uint32_t hoveredId = 0, pressedId = 0, grippedId = 0, clickedId = 0;
	double hoveredSince = 0.0, clickedAt = 0.0;
	bool wasDown = false;
	pod::Vector2f mouseAt = {};
	float repeatAt = 0.0f;
	uf::stl::unordered_map<uf::stl::string, bool> padWas;
	bool hoveringNow = false;
	// the keyboard's field
	uint32_t typingId = 0;
	uint64_t frameNo = 0, typingSince = 0;
	uf::gui::Root* rootOf( uf::gui::Panel* panel ) {
		while ( panel && panel->parent ) panel = panel->parent;
		for ( auto* root : ::attached ) if ( root->panel == panel ) return root;
		return NULL;
	}
	// a scroll bar's track and grip (laid out)
	struct Bar { pod::Vector4f track = {}, grip = {}; float over = 0.0f; };
	Bar barOf( const uf::gui::Panel& p ) {
		Bar b;
		b.over = p.content - p.view.w;
		if ( !p.scroll || b.over <= 0.5f ) { b.over = 0.0f; return b; }
		const float w = uf::gui::skinOf( p ).bar;
		b.track = { p.view.x + p.view.z, p.view.y, w, p.view.w };
		const float h = std::min( p.view.w, std::max( w * 2.0f, p.view.w * p.view.w / p.content ) );
		b.grip = { b.track.x, b.track.y + ( p.view.w - h ) * p.scrolled / b.over, w, h };
		return b;
	}
}

namespace {
	uf::stl::vector<uf::gui::Root*> buried;
}
void uf::gui::bury( Root* root ) {
	if ( !root ) return;
	uf::gui::detach( *root );
	root->dismiss = {};
	::buried.emplace_back( root );
}
void uf::gui::keyboard::take( Panel& panel ) {
	if ( auto* was = holder(); was && was != &panel ) give( *was );
	uf::inputs::focus( &panel, false );
	::typingId = panel.id;
	::typingSince = ::frameNo;
}
void uf::gui::keyboard::give( const Panel& panel ) {
	if ( ::typingId != panel.id ) return;
	uf::inputs::release( &panel );
	::typingId = 0;
}
uf::gui::Panel* uf::gui::keyboard::holder() { return uf::gui::find( ::typingId ); }

uf::gui::Panel::~Panel() {
	uf::gui::keyboard::give( *this );
	::byId.erase( id );
	for ( auto* child : children ) { child->parent = NULL; delete child; }
	children.clear();
}

bool uf::gui::Panel::takes() const {
	if ( !mouse || !visible ) return false;
	return focusable() || scroll || ground.w != 0.0f || !handlers.empty() || ( events.is_object() && !events.empty() );
}
bool uf::gui::Panel::grabs( const pod::Vector2f& point ) const {
	const auto bar = ::barOf( *this );
	return bar.over > 0.0f && v::within( point, toDrawn( bar.track ) );
}
pod::Vector4f uf::gui::Panel::toDrawn( const pod::Vector4f& laid ) const {
	const float s = box.z > 0.0f ? drawn.z / box.z : box.w > 0.0f ? drawn.w / box.w : 1.0f;
	return { drawn.x + ( laid.x - box.x ) * s, drawn.y + ( laid.y - box.y ) * s, laid.z * s, laid.w * s };
}
pod::Vector4f uf::gui::Panel::inner( const Skin&, const pod::Vector4f& b ) const {
	return { b.x + padding.x, b.y + padding.y, std::max( 0.0f, b.z - padding.x - padding.z ), std::max( 0.0f, b.w - padding.y - padding.w ) };
}

pod::Vector2f uf::gui::Panel::measure( float width ) const { return measureChildren( width ); }
pod::Vector2f uf::gui::Panel::measureChildren( float width ) const {
	float stackW = 0.0f, stackH = 0.0f, maxW = 0.0f, maxH = 0.0f;
	float x = 0.0f, y = 0.0f, row = 0.0f, flowW = 0.0f; // a flow's
	for ( const auto* c : children ) {
		if ( !c->visible ) continue;
		const float mw = c->margin.x + c->margin.z, mh = c->margin.y + c->margin.w;
		if ( flow && c->dock == Dock::NONE ) {
			const auto s = sizeIn( *c, { width, 0.0f } );
			if ( x > 0.0f && width > 0.0f && x + s.x + mw > width ) { x = 0.0f; y += row + spacing; row = 0.0f; }
			x += s.x + mw; flowW = std::max( flowW, x ); x += spacing;
			row = std::max( row, s.y + mh );
			continue;
		}
		switch ( c->dock ) {
			case Dock::TOP: case Dock::BOTTOM: {
				const float w = width > 0.0f ? width - mw : widthAt( *c, 0.0f );
				stackH += heightAt( *c, w, 0.0f ) + mh; maxW = std::max( maxW, w + mw );
			} break;
			case Dock::LEFT: case Dock::RIGHT: { const float w = widthAt( *c, 0.0f ); stackW += w + mw; maxH = std::max( maxH, heightAt( *c, w, 0.0f ) + mh ); } break;
			default: { const auto s = sizeIn( *c, { 0.0f, 0.0f } ); maxW = std::max( maxW, c->position.x + s.x + mw ); maxH = std::max( maxH, c->position.y + s.y + mh ); } break;
		}
	}
	if ( flow ) { maxW = std::max( maxW, flowW ); maxH = std::max( maxH, y + row ); }
	return { std::max( maxW, stackW ), std::max( maxH, stackH ) };
}

void uf::gui::Panel::draw( const Skin& skin, const pod::Vector4f& b, float alpha, float scale ) const {
	const bool skinned = ground.w < 0.0f;
	const float radius = ( round >= 0.0f ? round : skinned ? skin.round : 0.0f ) * scale;
	const auto g = skinned ? skin.ground : ground;
	const bool imaged = skinned && ( ( kind == "window" && uf::gui::paint::part( skin, "window", b, scale, color, alpha ) ) || uf::gui::paint::part( skin, "panel", b, scale, color, alpha ) );
	if ( g.w > 0.0f && !imaged ) uf::gui::paint::fill( b, v::tinted( g, color, alpha ), radius );
	if ( border.w < 0.0f && skin.bevel ) uf::gui::paint::bevel( skin, b, scale, false, color, alpha );
	else if ( border.w != 0.0f ) uf::gui::paint::frame( b, v::tinted( border.w < 0.0f ? skin.accent : border, color, alpha ), skin.edge * scale, radius );
}
void uf::gui::Panel::drawOver( const Skin& skin, const pod::Vector4f&, float alpha, float scale ) const {
	const auto bar = ::barOf( *this );
	if ( bar.over <= 0.0f ) return;
	uf::gui::paint::well( skin, toDrawn( bar.track ), scale, color, alpha * 0.6f, false );
	const bool lit = ::grippedId == id || ( hovered && v::within( ::mouseAt, toDrawn( bar.grip ) ) );
	if ( !uf::gui::paint::part( skin, "grip", toDrawn( bar.grip ), scale, color, alpha ) ) uf::gui::paint::control( skin, toDrawn( bar.grip ), scale, lit, ::grippedId == id, true, color, alpha );
}
bool uf::gui::Panel::act( const Event& e ) {
	const auto bar = ::barOf( *this );
	if ( bar.over <= 0.0f ) return false;
	if ( e.type == "wheel" ) {
		scrolled = std::clamp( scrolled - e.wheel * uf::gui::lineHeight( { .size = uf::gui::skinOf( *this ).size } ) * 3.0f, 0.0f, bar.over );
		return true; // (at its ends too: what it is in does not scroll instead)
	}
	if ( e.type == "press" && v::within( e.mouse, toDrawn( bar.track ) ) ) {
		const auto grip = toDrawn( bar.grip );
		if ( v::within( e.mouse, grip ) ) ::grippedId = id;
		else scrolled = std::clamp( scrolled + ( e.mouse.y < grip.y ? -view.w : view.w ), 0.0f, bar.over ); // a page
		return true;
	}
	if ( e.type == "drag" && ::grippedId == id ) {
		const float s = box.w > 0.0f ? drawn.w / box.w : 1.0f;
		const float room = std::max( 1.0f, view.w - bar.grip.w );
		scrolled = std::clamp( scrolled + e.delta.y / s * bar.over / room, 0.0f, bar.over );
		return true;
	}
	if ( e.type == "release" && ::grippedId == id ) { ::grippedId = 0; return true; }
	return false;
}

bool uf::gui::Panel::set( const uf::stl::string& key, const ext::json::Value& j ) {
	if ( key == "name" ) name = j.as<uf::stl::string>( name );
	else if ( key == "position" ) position = v::pair( j, position );
	else if ( key == "x" ) position.x = j.as<float>( position.x );
	else if ( key == "y" ) position.y = j.as<float>( position.y );
	else if ( key == "anchor" ) anchor = v::point( j, anchor );
	else if ( key == "pivot" ) pivot = v::point( j, pivot );
	else if ( key == "align" ) anchor = pivot = v::point( j, anchor );
	else if ( key == "size" ) {
		if ( j.is_array() && j.size() >= 2 ) { v::sized( j[0], size.x, part.x ); v::sized( j[1], size.y, part.y ); }
		else { v::sized( j, size.x, part.x ); size.y = size.x; part.y = part.x; }
	}
	else if ( key == "width" ) v::sized( j, size.x, part.x );
	else if ( key == "height" ) v::sized( j, size.y, part.y );
	else if ( key == "fit" ) fit = j.as<bool>( fit );
	else if ( key == "aspect" ) aspect = j.as<float>( aspect );
	else if ( key == "dock" ) {
		const auto d = j.as<uf::stl::string>( "" );
		dock = d == "top" ? Dock::TOP : d == "bottom" ? Dock::BOTTOM : d == "left" ? Dock::LEFT : d == "right" ? Dock::RIGHT : d == "fill" ? Dock::FILL : Dock::NONE;
	}
	else if ( key == "margin" ) margin = v::edges( j, margin );
	else if ( key == "padding" ) padding = v::edges( j, padding );
	else if ( key == "flow" ) flow = j.as<bool>( flow );
	else if ( key == "spacing" ) spacing = j.as<float>( spacing );
	else if ( key == "scroll" ) scroll = j.as<bool>( scroll );
	else if ( key == "scrolled" ) scrolled = j.as<float>( scrolled );
	else if ( key == "visible" ) visible = j.as<bool>( visible );
	else if ( key == "enabled" ) enabled = j.as<bool>( enabled );
	else if ( key == "mouse" ) mouse = j.as<bool>( mouse );
	else if ( key == "control" ) control = j.as<bool>( control );
	else if ( key == "clip" ) clip = j.as<bool>( clip );
	else if ( key == "alpha" ) alpha = j.as<float>( alpha );
	else if ( key == "scale" ) scale = j.as<float>( scale );
	else if ( key == "color" ) color = v::colour( j, color );
	else if ( key == "ground" ) ground = j.is_boolean() ? ( j.get<bool>() ? pod::Vector4f{ 0, 0, 0, -1 } : pod::Vector4f{} ) : v::colour( j, ground );
	else if ( key == "border" ) border = j.is_boolean() ? ( j.get<bool>() ? pod::Vector4f{ 0, 0, 0, -1 } : pod::Vector4f{} ) : v::colour( j, border );
	else if ( key == "round" ) round = j.as<float>( round );
	else if ( key == "skin" ) skin = j.as<uf::stl::string>( skin );
	else if ( key == "title" ) title = j.as<uf::stl::string>( title );
	else if ( key == "tooltip" ) tooltip = j.as<uf::stl::string>( tooltip );
	else if ( key == "on" ) events = j;
	else return false;
	return true;
}
ext::json::Value uf::gui::Panel::get( const uf::stl::string& key ) const {
	ext::json::Value j;
	if ( key == "kind" ) j = kind;
	else if ( key == "name" ) j = name;
	else if ( key == "position" ) j = v::json( { position.x, position.y } );
	else if ( key == "x" ) j = position.x;
	else if ( key == "y" ) j = position.y;
	else if ( key == "anchor" ) j = v::json( { anchor.x, anchor.y } );
	else if ( key == "pivot" ) j = v::json( { pivot.x, pivot.y } );
	else if ( key == "size" ) { j.emplace_back( v::sizeJson( size.x, part.x ) ); j.emplace_back( v::sizeJson( size.y, part.y ) ); }
	else if ( key == "width" ) j = v::sizeJson( size.x, part.x );
	else if ( key == "height" ) j = v::sizeJson( size.y, part.y );
	else if ( key == "fit" ) j = fit;
	else if ( key == "aspect" ) j = aspect;
	else if ( key == "dock" ) j = dock == Dock::TOP ? "top" : dock == Dock::BOTTOM ? "bottom" : dock == Dock::LEFT ? "left" : dock == Dock::RIGHT ? "right" : dock == Dock::FILL ? "fill" : "none";
	else if ( key == "margin" ) j = v::json( { margin.x, margin.y, margin.z, margin.w } );
	else if ( key == "padding" ) j = v::json( { padding.x, padding.y, padding.z, padding.w } );
	else if ( key == "flow" ) j = flow;
	else if ( key == "spacing" ) j = spacing;
	else if ( key == "scroll" ) j = scroll;
	else if ( key == "scrolled" ) j = scrolled;
	else if ( key == "content" ) j = content;
	else if ( key == "visible" ) j = visible;
	else if ( key == "enabled" ) j = enabled;
	else if ( key == "mouse" ) j = mouse;
	else if ( key == "control" ) j = control;
	else if ( key == "clip" ) j = clip;
	else if ( key == "alpha" ) j = alpha;
	else if ( key == "scale" ) j = scale;
	else if ( key == "color" ) j = v::json( { color.x, color.y, color.z, color.w } );
	else if ( key == "ground" ) j = v::json( { ground.x, ground.y, ground.z, ground.w } );
	else if ( key == "border" ) j = v::json( { border.x, border.y, border.z, border.w } );
	else if ( key == "round" ) j = round;
	else if ( key == "skin" ) j = skin;
	else if ( key == "title" ) j = title;
	else if ( key == "tooltip" ) j = tooltip;
	else if ( key == "box" ) j = v::json( { box.x, box.y, box.z, box.w } );
	else if ( key == "view" ) j = v::json( { view.x, view.y, view.z, view.w } );
	else if ( key == "hovered" ) j = hovered;
	else if ( key == "pressed" ) j = pressed;
	else if ( key == "selected" ) j = selected;
	else if ( key == "on" ) j = events;
	return j;
}

uf::gui::Panel* uf::gui::Panel::add( Panel* child ) {
	if ( !child ) return NULL;
	if ( child->parent ) { auto& siblings = child->parent->children; siblings.erase( std::remove( siblings.begin(), siblings.end(), child ), siblings.end() ); }
	child->parent = this;
	children.emplace_back( child );
	return child;
}
void uf::gui::Panel::remove( Panel* child ) {
	auto it = std::find( children.begin(), children.end(), child );
	if ( it == children.end() ) return;
	children.erase( it );
	child->parent = NULL;
	delete child;
}
void uf::gui::Panel::clear() {
	auto list = std::move( children );
	children.clear();
	for ( auto* child : list ) { child->parent = NULL; delete child; }
}
uf::gui::Panel* uf::gui::Panel::find( const uf::stl::string& wanted ) {
	if ( name == wanted ) return this;
	for ( auto* c : children ) if ( auto* found = c->find( wanted ) ) return found;
	return NULL;
}
uf::gui::Panel* uf::gui::Panel::at( const pod::Vector2f& p ) {
	if ( !visible ) return NULL;
	const bool inside = v::within( p, drawn );
	if ( ( clip || scroll ) && !inside ) return NULL;
	if ( inside && grabs( p ) ) return this;
	if ( !scroll || v::within( p, toDrawn( view ) ) ) for ( auto it = children.rbegin(); it != children.rend(); ++it ) if ( auto* found = ( *it )->at( p ) ) return found;
	return inside && takes() ? this : NULL;
}
void uf::gui::Panel::on( const uf::stl::string& type, const handler_t& handler ) { handlers[type].emplace_back( handler ); }
bool uf::gui::Panel::fire( const Event& event ) {
	const uint32_t self = id;
	bool handled = act( event );
	if ( !uf::gui::find( self ) ) return true;
	if ( auto it = handlers.find( event.type ); it != handlers.end() && !it->second.empty() ) {
		const auto copies = it->second; // (a handler may add or take handlers, or the panel)
		for ( const auto& handler : copies ) { handler( *this, event ); if ( !uf::gui::find( self ) ) return true; }
		handled = true;
	}
	if ( events.is_object() && events.contains( event.type ) ) {
		auto* root = ::rootOf( this );
		const auto& hooks = events[event.type];
		if ( root && root->hook ) {
			if ( hooks.is_array() ) for ( size_t i = 0; i < hooks.size(); ++i ) root->hook( *this, event, hooks[i] );
			else root->hook( *this, event, hooks );
		}
		handled = true;
	}
	// (what no one took goes to the parent: a click on a button's label is the button's; not what is of the panel alone)
	static const uf::stl::string own[] = { "enter", "leave", "drag", "step", "move", "close" };
	if ( !handled && parent && std::find( std::begin( own ), std::end( own ), event.type ) == std::end( own ) ) return parent->fire( event );
	return handled;
}

uf::gui::Panel::Panel() {
	id = ++::made;
	::byId[id] = this;
}
uf::gui::Panel* uf::gui::find( uint32_t id ) {
	if ( !id ) return NULL;
	auto it = ::byId.find( id );
	return it == ::byId.end() ? NULL : it->second;
}

void uf::gui::layout( Panel& panel, const pod::Vector4f& inside ) {
	const auto s = ::sizeIn( panel, { inside.z, inside.w } );
	::place( panel, { inside.x + panel.anchor.x * inside.z + panel.position.x - panel.pivot.x * s.x, inside.y + panel.anchor.y * inside.w + panel.position.y - panel.pivot.y * s.y, s.x, s.y } );
}

uf::gui::Root::~Root() { uf::gui::detach( *this ); }
void uf::gui::attach( Root& root ) {
	std::lock_guard<std::mutex> lock( ::rootsMutex );
	if ( std::find( ::attached.begin(), ::attached.end(), &root ) == ::attached.end() ) ::attached.emplace_back( &root );
}
void uf::gui::detach( Root& root ) {
	std::lock_guard<std::mutex> lock( ::rootsMutex );
	::attached.erase( std::remove( ::attached.begin(), ::attached.end(), &root ), ::attached.end() );
}
uf::stl::vector<uf::gui::Root*> uf::gui::roots() {
	std::lock_guard<std::mutex> lock( ::rootsMutex );
	auto list = ::attached;
	std::stable_sort( list.begin(), list.end(), []( const Root* a, const Root* b ) { return a->layer < b->layer; } );
	return list;
}
bool uf::gui::hovering() { return ::hoveringNow; }
bool uf::gui::modal() {
	// (the player's input asks from its own thread: a root is detached under the lock before its panel is deleted)
	std::lock_guard<std::mutex> lock( ::rootsMutex );
	for ( const auto* root : ::attached ) if ( root->modal && root->panel && root->panel->visible ) return true;
	return false;
}
pod::Vector2f uf::gui::mouse() { return ::mouseAt; }
namespace {
	void describe( const uf::gui::Panel& p, int depth, uf::stl::string& out ) {
		const auto text = p.get( "text" );
		const auto said = text.is_string() && !text.as<uf::stl::string>( "" ).empty() ? FMT_FORMAT( " \"{}\"", text.as<uf::stl::string>( "" ).substr( 0, 32 ) ) : uf::stl::string();
		out += FMT_FORMAT( "\n{}{} {} [{:.0f} {:.0f} {:.0f} {:.0f}]{}{}{}{}{}{}", uf::stl::string( depth * 2, ' ' ), p.kind, p.name.empty() ? "-" : p.name, p.box.x, p.box.y, p.box.z, p.box.w, p.visible ? "" : " hidden", p.hovered ? " hovered" : "", p.selected ? " selected" : "", p.pressed ? " pressed" : "", uf::gui::keyboard::holder() == &p ? " typing" : "", said );
		for ( const auto* c : p.children ) describe( *c, depth + 1, out );
	}
}
uf::stl::string uf::gui::describe() {
	uf::stl::string out = ::cursorShown ? "cursor out" : "cursor hidden";
	for ( const auto* root : uf::gui::roots() ) {
		out += FMT_FORMAT( "\nroot layer {}{}", root->layer, root->modal ? " modal" : "" );
		if ( root->panel ) ::describe( *root->panel, 1, out );
	}
	return out;
}

void uf::gui::animate( Panel& panel, const ext::json::Value& to, float seconds, const uf::stl::string& ease, const std::function<void()>& done ) {
	bool any = false;
	if ( to.is_object() ) for ( const auto& [ key, value ] : to.items() ) {
		const auto& target = (const ext::json::Value&) value;
		::tweens.erase( std::remove_if( ::tweens.begin(), ::tweens.end(), [&]( const Tween& t ) { return t.id == panel.id && t.key == key; } ), ::tweens.end() );
		Tween tween;
		tween.id = panel.id; tween.key = key; tween.seconds = std::max( 0.0f, seconds ); tween.smooth = ease != "linear"; tween.number = target.is_number();
		::numbers( panel.get( key ), tween.from );
		::numbers( target, tween.to );
		if ( tween.from.size() != tween.to.size() || tween.to.empty() ) { panel.set( key, target ); continue; } // (what can't be eased is set)
		::tweens.emplace_back( tween );
		any = true;
	}
	if ( !done ) return;
	if ( any ) ::tweens.back().done = done; else done();
}

void uf::gui::panels() {
	if ( !::listening ) {
		::listening = true;
		uf::hooks.addHook( "window:Mouse.CursorVisibility", []( pod::payloads::windowMouseCursorVisibility& payload ){ ::cursorShown = payload.mouse.visible; } );
	}
	++::frameNo;
	for ( auto* root : ::buried ) { delete root->panel; delete root; }
	::buried.clear();
	::stepTweens( uf::time::delta );
	auto list = uf::gui::roots();
	const auto screen = uf::gui::screen();

	// the mouse, to the front-most panel under it (laid out the frame before)
	pod::Vector2f mouse = {};
	bool open = ::cursorShown;
#if UF_USE_IMGUI
	open = open && !ext::imgui::capturingMouse;
#endif
	if ( auto* window = uf::Window::get() ) {
		const auto at = window->getMousePosition();
		const auto size = window->getSize();
		mouse = { (float) at.x * screen.x / std::max( 1.0f, (float) size.x ), (float) at.y * screen.y / std::max( 1.0f, (float) size.y ) }; // (the Dreamcast's are longs)
	} else open = false;
	const pod::Vector2f moved = mouse - ::mouseAt;
	::mouseAt = mouse;
	Panel* over = NULL;
	Root* overRoot = NULL;
	if ( open ) for ( auto it = list.rbegin(); it != list.rend() && !over; ++it ) if ( ( *it )->panel && ( over = ( *it )->panel->at( mouse ) ) ) overRoot = *it;
	::hoveringNow = over != NULL;
	auto* was = uf::gui::find( ::hoveredId );
	if ( was != over ) {
		::hoveredId = over ? over->id : 0;
		::hoveredSince = uf::time::current;
		if ( was ) { was->hovered = false; was->fire( Event{ "leave", mouse } ); }
		if ( over ) { over->hovered = true; over->fire( Event{ "enter", mouse } ); }
		over = uf::gui::find( ::hoveredId ); // (a handler may have taken it)
		// what the mouse comes to is what the keys have (what it is in: a list's row is its list), until they choose another
		for ( auto* p = over; p && overRoot; p = p->parent ) if ( p->focusable() ) { overRoot->selected = p->id; break; }
	}
	const bool down = open && uf::inputs::kbm::states::Mouse1;
	if ( down && !::wasDown ) {
		// (a click elsewhere takes the keyboard from a field, and closes a popup)
		if ( auto* typing = uf::gui::keyboard::holder(); typing && typing != over ) uf::gui::keyboard::give( *typing );
		bool dismissed = false;
		for ( auto* root : list ) {
			if ( !root->dismiss || root == overRoot ) continue;
			bool owners = false; // (a press on what opened it is that one's: it closes it itself)
			for ( auto* p = over; p && !owners; p = p->parent ) owners = p->id == root->owner;
			if ( owners ) continue;
			auto dismiss = root->dismiss; dismiss(); dismissed = true;
		}
		if ( dismissed ) list = uf::gui::roots();
		if ( over && over->enabled ) { ::pressedId = over->id; over->pressed = true; over->fire( Event{ "press", mouse } ); }
	}
	if ( down && ::wasDown && ( moved.x != 0.0f || moved.y != 0.0f ) ) if ( auto* pressed = uf::gui::find( ::pressedId ) ) pressed->fire( Event{ "drag", mouse, 0.0f, moved } );
	if ( !down && ::wasDown ) {
		if ( auto* pressed = uf::gui::find( ::pressedId ) ) {
			const uint32_t pid = pressed->id;
			pressed->pressed = false;
			pressed->fire( Event{ "release", mouse } );
			if ( ( pressed = uf::gui::find( pid ) ) && pressed == uf::gui::find( ::hoveredId ) && pressed->enabled ) {
				const bool twice = ::clickedId == pid && uf::time::current - ::clickedAt < 0.4;
				pressed->fire( Event{ "click", mouse } );
				if ( twice && ( pressed = uf::gui::find( pid ) ) ) { pressed->fire( Event{ "double", mouse } ); ::clickedId = 0; }
				else { ::clickedId = pid; ::clickedAt = uf::time::current; }
			}
		}
		::pressedId = 0;
		::grippedId = 0;
	}
	::wasDown = down;
	over = uf::gui::find( ::hoveredId );
	if ( over && open && uf::inputs::kbm::states::MouseWheel != 0.0f ) over->fire( Event{ "wheel", mouse, uf::inputs::kbm::states::MouseWheel / 120.0f } );

	// the keys (and a pad's), for the front-most modal root: Up and Down choose, Left and Right step, Enter uses, Escape goes back
	// (seen every frame, a Gui or not: a key held as one opens, Escape for the pause menu, is not a press to it; nor one held as a field lets the keyboard go)
	using namespace uf::inputs;
	const bool held = uf::inputs::focused() != NULL;
	const auto edge = [held]( const char* name, bool now, bool repeats ) {
		bool& was = ::padWas[name];
		if ( held ) { was = true; return false; }
		const bool first = now && !was;
		was = now;
		if ( first ) { ::repeatAt = (float) uf::time::current + 0.4f; return true; }
		if ( repeats && now && uf::time::current >= ::repeatAt ) { ::repeatAt = (float) uf::time::current + 0.12f; return true; }
		return false;
	};
	int step = 0, side = 0;
	const bool tab = edge( "tab", kbm::states::Tab, true ), shifted = kbm::states::LShift || kbm::states::RShift;
	if ( edge( "up", kbm::states::Up || controller::states::DPAD_UP || controller::states::L_DPAD_UP, true ) ) step = -1;
	if ( edge( "down", kbm::states::Down || controller::states::DPAD_DOWN || controller::states::L_DPAD_DOWN, true ) ) step = 1;
	if ( edge( "left", kbm::states::Left || controller::states::DPAD_LEFT || controller::states::L_DPAD_LEFT, true ) ) side = -1;
	if ( edge( "right", kbm::states::Right || controller::states::DPAD_RIGHT || controller::states::L_DPAD_RIGHT, true ) ) side = 1;
	const bool use = edge( "use", kbm::states::Enter || controller::states::A || controller::states::START, false );
	const bool back = edge( "back", kbm::states::Escape || controller::states::B, false );
	Root* modal = NULL;
	for ( auto it = list.rbegin(); it != list.rend() && !modal; ++it ) if ( ( *it )->modal && ( *it )->panel && ( *it )->panel->visible && ( *it )->panel->alpha > 0.0f ) modal = *it;
	if ( modal && !held ) {
		uf::stl::vector<Panel*> items;
		::collect( *modal->panel, items );
		auto* chosen = uf::gui::find( modal->selected );
		auto at = std::find( items.begin(), items.end(), chosen );
		if ( at == items.end() ) chosen = NULL;
		// Up and Down go to what is chosen first (a list's rows); not taken (at its ends), to the next; Tab always does
		const auto keyed = []( const char* type, float wheel = 0.0f ) { Event e{ type, {}, wheel }; e.keys = true; return e; };
		int move = 0;
		if ( step != 0 && !( chosen && chosen->enabled && chosen->fire( keyed( "move", (float) step ) ) ) ) move = step;
		if ( tab ) move = shifted ? -1 : 1;
		if ( move != 0 && !items.empty() ) {
			chosen = uf::gui::find( modal->selected );
			at = std::find( items.begin(), items.end(), chosen );
			const int n = (int) items.size();
			const int index = at != items.end() ? (int) ( at - items.begin() ) : ( move > 0 ? -1 : n );
			chosen = items[( ( index + move ) % n + n ) % n];
			modal->selected = chosen->id;
			chosen->fire( keyed( "select" ) );
		}
		chosen = uf::gui::find( modal->selected );
		if ( side != 0 && chosen && chosen->enabled ) chosen->fire( keyed( "step", (float) side ) );
		if ( use && chosen && chosen->enabled ) chosen->fire( keyed( "click" ) );
		if ( back && modal->panel ) modal->panel->fire( keyed( "back" ) );
	}

	// what is typed, to the field that has the keyboard (not what came the frame it took it: the Enter that did)
	if ( auto* typing = uf::gui::keyboard::holder() ) {
		if ( uf::inputs::focused() != typing ) ::typingId = 0; // (something else took it: the console)
		else if ( typing->kind == "entry" && ::typingSince != ::frameNo ) {
			const uint32_t tid = typing->id;
			const auto& events = uf::inputs::events();
			bool toggle = false; // (the console's key types its character too)
			for ( const auto& e : events ) toggle = toggle || ( e.type == uf::inputs::Event::KEY && e.pressed && e.text == "Tilde" );
			for ( const auto& e : events ) {
				auto* entry = (Entry*) uf::gui::find( tid );
				if ( !entry || !entry->typing() ) break;
				if ( e.type == uf::inputs::Event::TEXT ) { if ( !( toggle && ( e.text == "`" || e.text == "~" ) ) ) entry->insert( e.text ); }
				else if ( e.pressed ) entry->key( e.text, e.ctrl );
			}
		}
	}

	// laid out and drawn, each root over the screen
	for ( auto* root : uf::gui::roots() ) {
		if ( !root->panel ) continue;
		uf::stl::vector<Panel*> items;
		::collect( *root->panel, items );
		for ( auto* item : items ) item->selected = root == modal && item->id == root->selected;
		uf::gui::layout( *root->panel, { 0, 0, screen.x, screen.y } );
		::draw( *root->panel, Pen{} );
	}

	// what the mouse rests on says what it is, over all of it
	over = uf::gui::find( ::hoveredId );
	if ( over && !over->tooltip.empty() && uf::time::current - ::hoveredSince > 0.5 && !::pressedId ) {
		const auto& skin = uf::gui::skinOf( *over );
		uf::gui::Style style = { .size = skin.size * 0.85f, .color = skin.text, .font = skin.face };
		const auto size = uf::gui::measure( over->tooltip, style );
		const float pad = skin.pad * 0.75f;
		pod::Vector4f b = { mouse.x + 14.0f, mouse.y + 20.0f, size.x + pad * 2.0f, size.y + pad };
		b.x = std::min( b.x, screen.x - b.z ); b.y = b.y + b.w > screen.y ? mouse.y - b.w - 4.0f : b.y;
		uf::gui::paint::fill( b, { skin.ground.x, skin.ground.y, skin.ground.z, std::max( 0.95f, skin.ground.w ) }, skin.roundControl );
		if ( skin.bevel ) uf::gui::paint::bevel( skin, b, 1.0f, false, { 1, 1, 1, 1 }, 1.0f );
		else uf::gui::rect( { b.x, b.y, skin.edge, b.w }, skin.accent );
		uf::gui::text( { b.x + pad, b.y + pad * 0.5f }, over->tooltip, style );
	}
}
