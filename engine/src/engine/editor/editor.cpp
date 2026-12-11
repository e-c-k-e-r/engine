#include <uf/engine/editor/editor.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/camera/camera.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/time/time.h>
#include <uf/utils/io/inputs.h>
#include <uf/utils/io/console.h>
#include <uf/utils/io/fmt.h>
#include <uf/utils/hook/hook.h>
#include <uf/utils/window/window.h>
#include <uf/utils/renderer/renderer.h>
#include <uf/utils/debug/draw.h>
#include <uf/engine/gui/gui.h>
#include <uf/utils/io/vfs.h>
#include <uf/engine/graph/graph.h>
#include "../ext/gui/behavior.h"
#include <uf/ext/imgui/imgui.h>

#include <atomic>
#include <cmath>

#if UF_USE_IMGUI
	#include <imgui/imgui.h>
	#include <imgui/imgui_stdlib.h>
#endif

bool uf::editor::enabled = false;

pod::Transform<> uf::editor::transformOf( const Orbit& orbit ) {
	pod::Transform<> transform;
	transform.orientation = uf::quaternion::multiply( uf::quaternion::axisAngle( pod::Vector3f{ 0, 1, 0 }, orbit.yaw ), uf::quaternion::axisAngle( pod::Vector3f{ 1, 0, 0 }, orbit.pitch ) );
	transform.position = orbit.pivot - uf::quaternion::rotate( transform.orientation, pod::Vector3f{ 0, 0, 1 } ) * orbit.distance;
	return transform;
}
uf::editor::Orbit uf::editor::orbitOf( const pod::Vector3f& eye, const pod::Vector3f& forward, float distance ) {
	const auto f = uf::vector::normalize( forward );
	Orbit orbit;
	orbit.yaw = std::atan2( f.x, f.z );
	orbit.pitch = std::asin( std::clamp( -f.y, -1.0f, 1.0f ) );
	orbit.distance = distance;
	orbit.pivot = eye + f * distance;
	return orbit;
}

pod::Vector3f uf::editor::eulerOf( const pod::Quaternion<>& orientation ) {
	pod::Transform<> transform;
	transform.orientation = orientation;
	const auto axes = uf::transform::axes( transform );
	return { std::asin( std::clamp( -axes.forward.y, -1.0f, 1.0f ) ), std::atan2( axes.forward.x, axes.forward.z ), std::atan2( axes.right.y, axes.up.y ) };
}
pod::Quaternion<> uf::editor::orientationOf( const pod::Vector3f& euler ) {
	const auto yaw = uf::quaternion::axisAngle( pod::Vector3f{ 0, 1, 0 }, euler.y );
	const auto pitch = uf::quaternion::axisAngle( pod::Vector3f{ 1, 0, 0 }, euler.x );
	const auto roll = uf::quaternion::axisAngle( pod::Vector3f{ 0, 0, 1 }, euler.z );
	return uf::quaternion::multiply( uf::quaternion::multiply( yaw, pitch ), roll );
}

#if UF_USE_IMGUI
namespace {
	constexpr float PI = 3.14159265358979f;
	constexpr float PITCH = PI * 0.5f - 0.001f; // (straight up or down has no right)

	uf::Object* entity = NULL; // the camera's, made once
	std::atomic<uf::Object*> looking{ NULL }; // it, while editing
	uf::editor::Orbit orbit;
	struct { float fov = 90.0f * PI / 180.0f; pod::Vector2f clip = { 0.1f, 0.0f }; } lens; // the player's: a far of 0 is the reverse infinite projection the renderer's depth test expects
	float reach() { return ::lens.clip.y > 0.0f ? ::lens.clip.y : 4096.0f; } // as far as a pick or a zoom goes

	enum class Drag { NONE, ORBIT, PAN, ZOOM } drag = Drag::NONE;
	pod::Vector2i mouseAt = {};
	bool mouseSeen = false;
	uf::stl::unordered_map<const void*, bool> held; // keys as they were, for a press

	bool pressed( const uf::inputs::state_t& key ) {
		bool& was = ::held[&key];
		const bool now = key && !was;
		was = key;
		return now;
	}

	// the camera where the orbit says, with the lens over the render target
	void place() {
		auto& camera = ::entity->getComponent<uf::Camera>();
		auto& transform = ::entity->getComponent<pod::Transform<>>();
		const auto placed = uf::editor::transformOf( ::orbit );
		transform.position = placed.position;
		transform.orientation = placed.orientation;
		transform.reference = NULL;
		camera.setTransform( transform );
		const float aspect = uf::renderer::settings::height > 0 ? (float) uf::renderer::settings::width / (float) uf::renderer::settings::height : 16.0f / 9.0f;
		camera.setProjection( uf::matrix::perspective( ::lens.fov, aspect, ::lens.clip.x, ::lens.clip.y ) );
		camera.update();
	}
	// looks along `forward` at the same pivot
	void view( const pod::Vector3f& forward ) {
		::orbit = uf::editor::orbitOf( ::orbit.pivot - uf::vector::normalize( forward ) * ::orbit.distance, forward, ::orbit.distance );
	}
	bool view( const uf::stl::string& name ) {
		static const uf::stl::unordered_map<uf::stl::string, pod::Vector3f> views = {
			{ "front", { 0, 0, -1 } }, { "back", { 0, 0, 1 } }, { "right", { -1, 0, 0 } }, { "left", { 1, 0, 0 } }, { "top", { 0, -1, 0 } }, { "bottom", { 0, 1, 0 } },
		};
		auto it = views.find( name );
		if ( it == views.end() ) return false;
		::view( it->second );
		return true;
	}

	uf::Object* pick( const pod::Vector2i& at );
	void choose( uf::Object* entity );
	void frame();

	// Blender's: the middle button turns about the pivot, with Shift pans, with Ctrl zooms, as the wheel does; the numpad's 1, 3 and 7 look from the front, the right and the top (with Ctrl the other side), 2 4 6 8 turn by 15 degrees
	void control() {
		auto* window = uf::Window::get();
		if ( !window ) return;
		const auto at = window->getMousePosition();
		const pod::Vector2i moved = ::mouseSeen ? pod::Vector2i{ at.x - ::mouseAt.x, at.y - ::mouseAt.y } : pod::Vector2i{};
		::mouseAt = at;
		::mouseSeen = true;

		using namespace uf::inputs::kbm::states;
		const bool shift = LShift || RShift, ctrl = LControl || RControl;
		const bool panel = ext::imgui::capturingMouse; // (a drag that started on the world goes on over a panel)
		if ( !Mouse3 ) ::drag = Drag::NONE;
		else if ( ::drag != Drag::NONE || !panel ) ::drag = shift ? Drag::PAN : ctrl ? Drag::ZOOM : Drag::ORBIT; // (what is held now: Shift pressed during a turn pans)

		const float height = (float) std::max( 1, window->getSize().y );
		switch ( ::drag ) {
			case Drag::ORBIT:
				::orbit.yaw -= moved.x * 0.006f;
				::orbit.pitch = std::clamp( ::orbit.pitch + moved.y * 0.006f, -PITCH, PITCH );
			break;
			case Drag::PAN: {
				// the pivot follows the mouse: a pixel is as far at the pivot's distance as the lens makes it
				const auto axes = uf::transform::axes( uf::editor::transformOf( ::orbit ) );
				const float perPixel = 2.0f * ::orbit.distance * std::tan( ::lens.fov * 0.5f ) / height;
				::orbit.pivot += ( axes.right * (float) -moved.x + axes.up * (float) moved.y ) * perPixel;
			} break;
			case Drag::ZOOM: ::orbit.distance *= std::exp( moved.y * 0.01f ); break;
			default: break;
		}
		if ( MouseWheel != 0 && !panel ) ::orbit.distance *= std::pow( 0.85f, MouseWheel / 120.0f );
		::orbit.distance = std::clamp( ::orbit.distance, 0.05f, ::reach() * 0.5f );

		// a left click on the world picks what is under it (nothing: none)
		if ( ::pressed( Mouse1 ) && !panel ) ::choose( ::pick( at ) );

		if ( ::pressed( F ) ) ::frame();
		if ( ::pressed( Numpad1 ) ) ::view( ctrl ? "back" : "front" );
		if ( ::pressed( Numpad3 ) ) ::view( ctrl ? "left" : "right" );
		if ( ::pressed( Numpad7 ) ) ::view( ctrl ? "bottom" : "top" );
		if ( ::pressed( Numpad4 ) ) ::orbit.yaw += PI / 12.0f;
		if ( ::pressed( Numpad6 ) ) ::orbit.yaw -= PI / 12.0f;
		if ( ::pressed( Numpad8 ) ) ::orbit.pitch = std::clamp( ::orbit.pitch - PI / 12.0f, -PITCH, PITCH );
		if ( ::pressed( Numpad2 ) ) ::orbit.pitch = std::clamp( ::orbit.pitch + PI / 12.0f, -PITCH, PITCH );
	}

	uf::stl::string sceneName() {
		if ( uf::scene::scenes.empty() ) return "";
		auto& scene = uf::scene::getCurrentScene();
		return scene.hasComponent<uf::Serializer>() ? scene.getComponent<uf::Serializer>()["system"]["scene"].as<uf::stl::string>( "" ) : uf::stl::string( "" );
	}

	// the floor's grid (y = 0) about the point under the eye, a power of ten apart that suits how high the eye is over it (so it is near at any height, and does not reach the horizon from near the ground), every tenth line brighter, and the world's axes through the origin: x red, y green, z blue
	void grid() {
		const auto eye = uf::editor::transformOf( ::orbit ).position;
		const float height = std::max( std::fabs( eye.y ), 1.0f );
		const float spacing = std::pow( 10.0f, std::floor( std::log10( height ) ) );
		const int cells = 40;
		const float extent = spacing * cells;
		const float lift = -std::max( 0.005f, height * 0.002f ); // under a floor at 0, which hides it as Blender's does (a line's depth does not follow a surface it grazes, so not too near)
		const pod::Vector3f centre = { std::round( eye.x / spacing ) * spacing, lift, std::round( eye.z / spacing ) * spacing };
		const pod::Vector4f minor = { 0.28f, 0.28f, 0.3f, 1 }, major = { 0.45f, 0.45f, 0.48f, 1 };
		for ( int i = -cells; i <= cells; ++i ) {
			const float x = centre.x + i * spacing, z = centre.z + i * spacing;
			const bool xMajor = std::fmod( std::round( x / spacing ), 10.0f ) == 0, zMajor = std::fmod( std::round( z / spacing ), 10.0f ) == 0;
			if ( std::fabs( x ) > spacing * 0.5f ) uf::debug::drawLine( { x, lift, centre.z - extent }, { x, lift, centre.z + extent }, xMajor ? major : minor );
			if ( std::fabs( z ) > spacing * 0.5f ) uf::debug::drawLine( { centre.x - extent, lift, z }, { centre.x + extent, lift, z }, zMajor ? major : minor );
		}
		uf::debug::drawLine( { centre.x - extent, lift, 0 }, { centre.x + extent, lift, 0 }, { 0.85f, 0.2f, 0.2f, 1 } );
		uf::debug::drawLine( { 0, lift, centre.z - extent }, { 0, lift, centre.z + extent }, { 0.2f, 0.4f, 0.9f, 1 } );
		uf::debug::drawLine( { 0, 0, 0 }, { 0, spacing * 5, 0 }, { 0.3f, 0.8f, 0.3f, 1 } );
	}

	// what is picked: kept by uid, it may be gone
	uf::Object* selected = NULL;
	size_t selectedUid = 0;
	uf::Object* selection() { return uf::Entity::alive( ::selected, ::selectedUid ) ? ::selected : NULL; }
	void choose( uf::Object* entity ) {
		::selected = entity;
		::selectedUid = entity ? entity->getUid() : 0;
	}

	pod::Vector2f viewport() {
		auto* window = uf::Window::get();
		const auto size = window ? window->getSize() : pod::Vector2i{ (int) uf::renderer::settings::width, (int) uf::renderer::settings::height };
		return { (float) std::max( 1, size.x ), (float) std::max( 1, size.y ) };
	}
	float aspect() { return uf::renderer::settings::height > 0 ? (float) uf::renderer::settings::width / (float) uf::renderer::settings::height : 16.0f / 9.0f; }
	// the ray through a pixel of the window
	pod::Ray rayAt( const pod::Vector2i& at ) {
		const auto transform = uf::editor::transformOf( ::orbit );
		const auto axes = uf::transform::axes( transform );
		const auto size = ::viewport();
		const float tanY = std::tan( ::lens.fov * 0.5f ), tanX = tanY * ::aspect();
		const float x = ( 2.0f * ( at.x + 0.5f ) / size.x - 1.0f ) * tanX, y = ( 1.0f - 2.0f * ( at.y + 0.5f ) / size.y ) * tanY;
		return pod::Ray{ transform.position, uf::vector::normalize( axes.forward + axes.right * x + axes.up * y ) };
	}
	// where a point is in the window, and how far in front (<= 0 behind)
	pod::Vector3f onScreen( const pod::Vector3f& point ) {
		const auto transform = uf::editor::transformOf( ::orbit );
		const auto axes = uf::transform::axes( transform );
		const auto size = ::viewport();
		const auto v = point - transform.position;
		const float depth = uf::vector::dot( v, axes.forward );
		if ( depth <= 0.0f ) return { 0, 0, depth };
		const float tanY = std::tan( ::lens.fov * 0.5f ), tanX = tanY * ::aspect();
		const float x = uf::vector::dot( v, axes.right ) / ( depth * tanX ), y = uf::vector::dot( v, axes.up ) / ( depth * tanY );
		return { ( x + 1.0f ) * 0.5f * size.x, ( 1.0f - y ) * 0.5f * size.y, depth };
	}
	// what can be picked by where it is, having no body to hit: what the scene has that is not the Gui, the camera or the scene
	template<typename F> void bodiless( F each ) {
		auto& scene = uf::scene::getCurrentScene();
		for ( auto* entity : scene.getGraph() ) {
			auto* object = (uf::Object*) entity;
			if ( object == &scene || object == ::entity || object->hasComponent<pod::PhysicsBody>() || !object->hasComponent<pod::Transform<>>() || object->hasComponent<ext::GuiBehavior::Metadata>() ) continue;
			each( *object, uf::transform::flatten( object->getComponent<pod::Transform<>>() ).position );
		}
	}
	// the body the ray hits, or a bodiless thing within a few pixels of the mouse that is nearer
	uf::Object* pick( const pod::Vector2i& at ) {
		auto& scene = uf::scene::getCurrentScene();
		const auto ray = ::rayAt( at );
		uf::Object* picked = NULL;
		float nearest = FLT_MAX;
		if ( scene.hasComponent<pod::World>() ) {
			const auto hit = uf::physics::rayCast( ray, uf::physics::getWorld(), ::reach(), pod::Collider::CATEGORY_ALL );
			if ( hit.hit && hit.body && hit.body->object ) { picked = hit.body->object; nearest = hit.contact.penetration; }
		}
		float closest = 12.0f; // pixels
		::bodiless( [&]( uf::Object& object, const pod::Vector3f& position ) {
			const auto screen = ::onScreen( position );
			if ( screen.z <= ::lens.clip.x ) return;
			const float off = std::hypot( screen.x - at.x, screen.y - at.y );
			const float away = uf::vector::norm( position - ray.origin );
			if ( off < closest && away < nearest ) { closest = off; picked = &object; nearest = away; }
		});
		return picked;
	}
	// the selection in the middle of the view, near enough to fill some of it
	void frame() {
		auto* chosen = ::selection();
		if ( !chosen ) return;
		if ( chosen->hasComponent<pod::PhysicsBody>() ) {
			const auto& bounds = chosen->getComponent<pod::PhysicsBody>().bounds;
			::orbit.pivot = ( bounds.min + bounds.max ) * 0.5f;
			::orbit.distance = std::clamp( uf::vector::norm( bounds.max - bounds.min ) * 1.5f, 1.0f, ::reach() * 0.25f );
		} else if ( chosen->hasComponent<pod::Transform<>>() ) {
			::orbit.pivot = uf::transform::flatten( chosen->getComponent<pod::Transform<>>() ).position;
			::orbit.distance = 4.0f;
		}
	}
	void box( const pod::AABB& bounds, const pod::Vector4f& colour ) {
		const auto& a = bounds.min; const auto& b = bounds.max;
		const pod::Vector3f c[8] = { { a.x, a.y, a.z }, { b.x, a.y, a.z }, { b.x, b.y, a.z }, { a.x, b.y, a.z }, { a.x, a.y, b.z }, { b.x, a.y, b.z }, { b.x, b.y, b.z }, { a.x, b.y, b.z } };
		const int edges[12][2] = { { 0, 1 }, { 1, 2 }, { 2, 3 }, { 3, 0 }, { 4, 5 }, { 5, 6 }, { 6, 7 }, { 7, 4 }, { 0, 4 }, { 1, 5 }, { 2, 6 }, { 3, 7 } };
		for ( auto& e : edges ) uf::debug::drawLine( c[e[0]], c[e[1]], colour );
	}
	// a cross the same size on screen wherever it is
	void cross( const pod::Vector3f& at, float pixels, const pod::Vector4f& colour ) {
		const auto eye = uf::editor::transformOf( ::orbit ).position;
		const float size = pixels * 2.0f * std::tan( ::lens.fov * 0.5f ) * uf::vector::norm( at - eye ) / ::viewport().y;
		uf::debug::drawLine( at - pod::Vector3f{ size, 0, 0 }, at + pod::Vector3f{ size, 0, 0 }, colour );
		uf::debug::drawLine( at - pod::Vector3f{ 0, size, 0 }, at + pod::Vector3f{ 0, size, 0 }, colour );
		uf::debug::drawLine( at - pod::Vector3f{ 0, 0, size }, at + pod::Vector3f{ 0, 0, size }, colour );
	}
	// the bodiless things' marks, and what is selected: its body's bounds, or a bigger mark
	void marks() {
		const pod::Vector4f orange = { 1.0f, 0.55f, 0.1f, 1 };
		auto* chosen = ::selection();
		::bodiless( [&]( uf::Object& object, const pod::Vector3f& position ) {
			if ( &object != chosen ) ::cross( position, 5.0f, { 0.6f, 0.6f, 0.65f, 1 } );
		});
		if ( !chosen ) return;
		if ( chosen->hasComponent<pod::PhysicsBody>() ) ::box( chosen->getComponent<pod::PhysicsBody>().bounds, orange );
		else if ( chosen->hasComponent<pod::Transform<>>() ) ::cross( uf::transform::flatten( chosen->getComponent<pod::Transform<>>() ).position, 10.0f, orange );
	}

	// what was changed, by entity: as it was before (to revert to), and where (to save)
	struct Edits {
		pod::Transform<> transform;
		ext::json::Value metadata;
		bool moved = false;
		uf::stl::vector<uf::stl::vector<uf::stl::string>> paths;
	};
	uf::stl::unordered_map<size_t, Edits> edits;
	Edits& edited( uf::Object& entity ) {
		auto it = ::edits.find( entity.getUid() );
		if ( it != ::edits.end() ) return it->second;
		auto& made = ::edits[entity.getUid()];
		if ( entity.hasComponent<pod::Transform<>>() ) made.transform = entity.getComponent<pod::Transform<>>();
		if ( entity.hasComponent<uf::Serializer>() ) made.metadata = entity.getComponent<uf::Serializer>();
		return made;
	}
	void revert( uf::Object& entity ) {
		auto it = ::edits.find( entity.getUid() );
		if ( it == ::edits.end() ) return;
		if ( entity.hasComponent<pod::Transform<>>() ) {
			auto& transform = entity.getComponent<pod::Transform<>>();
			auto* reference = transform.reference;
			transform = it->second.transform;
			transform.reference = reference;
		}
		if ( entity.hasComponent<uf::Serializer>() ) {
			(ext::json::Value&) entity.getComponent<uf::Serializer>() = it->second.metadata;
			entity.callHook( "object:Deserialize.%UID%" );
		}
		::edits.erase( it );
	}

	// a value by its path as a file writes it (transform/position, metadata/light/power): what the console's `editor get` and `editor set` take
	uf::stl::vector<uf::stl::string> pathOf( const uf::stl::string& text ) {
		uf::stl::vector<uf::stl::string> path;
		for ( auto& part : uf::string::split( text, "/" ) ) if ( !part.empty() ) path.emplace_back( part );
		return path;
	}
	ext::json::Value* metadataAt( uf::Object& entity, const uf::stl::vector<uf::stl::string>& path, bool make ) {
		if ( path.size() < 2 || path[0] != "metadata" || !entity.hasComponent<uf::Serializer>() ) return NULL;
		ext::json::Value* at = &(ext::json::Value&) entity.getComponent<uf::Serializer>();
		for ( size_t i = 1; i < path.size(); ++i ) {
			if ( ext::json::isArray( *at ) ) {
				const size_t index = std::strtoul( path[i].c_str(), NULL, 10 );
				if ( index >= at->size() ) return NULL;
				at = &(*at)[index];
			} else {
				if ( !make && ( !ext::json::isObject( *at ) || !at->contains( path[i] ) ) ) return NULL;
				at = &(*at)[path[i]];
			}
		}
		return at;
	}
	ext::json::Value get( uf::Object& entity, const uf::stl::vector<uf::stl::string>& path ) {
		if ( path.size() == 2 && path[0] == "transform" && entity.hasComponent<pod::Transform<>>() ) {
			const auto& transform = entity.getComponent<pod::Transform<>>();
			if ( path[1] == "position" ) return uf::vector::encode( transform.position );
			if ( path[1] == "scale" ) return uf::vector::encode( transform.scale );
			if ( path[1] == "orientation" ) return uf::vector::encode( transform.orientation );
			if ( path[1] == "rotation" ) return uf::vector::encode( uf::editor::eulerOf( transform.orientation ) * ( 180.0f / PI ) );
		}
		auto* at = ::metadataAt( entity, path, false );
		return at ? *at : ext::json::null();
	}
	bool set( uf::Object& entity, const uf::stl::vector<uf::stl::string>& path, const ext::json::Value& value ) {
		if ( path.size() == 2 && path[0] == "transform" && entity.hasComponent<pod::Transform<>>() ) {
			auto& transform = entity.getComponent<pod::Transform<>>();
			const bool first = !::edits.count( entity.getUid() );
			const auto before = transform;
			if ( path[1] == "position" ) transform.position = uf::vector::decode( value, transform.position );
			else if ( path[1] == "scale" ) transform.scale = uf::vector::decode( value, transform.scale );
			else if ( path[1] == "orientation" ) transform.orientation = uf::vector::decode( value, transform.orientation );
			else if ( path[1] == "rotation" ) transform.orientation = uf::editor::orientationOf( uf::vector::decode( value, pod::Vector3f{} ) * ( PI / 180.0f ) );
			else return false;
			auto& made = ::edited( entity );
			if ( first ) made.transform = before;
			made.moved = true;
			return true;
		}
		if ( !::metadataAt( entity, path, false ) && !::metadataAt( entity, { path.begin(), path.end() - 1 }, false ) && path.size() > 2 ) return false;
		const bool first = !::edits.count( entity.getUid() );
		const ext::json::Value was = first && entity.hasComponent<uf::Serializer>() ? (ext::json::Value) entity.getComponent<uf::Serializer>() : ext::json::Value();
		auto* at = ::metadataAt( entity, path, true );
		if ( !at ) return false;
		*at = value;
		auto& made = ::edited( entity );
		if ( first ) made.metadata = was;
		const uf::stl::vector<uf::stl::string> where( path.begin() + 1, path.end() );
		if ( std::find( made.paths.begin(), made.paths.end(), where ) == made.paths.end() ) made.paths.emplace_back( where );
		entity.callHook( "object:Deserialize.%UID%" );
		return true;
	}

	// where an entity's changes are written: its own file, or the file of the graph it is a node of (`metadata.graph.tags`, by its name), or nowhere
	struct Target {
		uf::stl::string file;
		uf::stl::vector<uf::stl::string> prefix; // to its transform and metadata in that file
		uf::stl::string node; // a graph's node's name
		uf::Object* owner = NULL; // and its graph's entity, whose metadata has the tags as they were put together from the file and what it imports
		uf::stl::string why; // why there is none
	};
	Target targetOf( uf::Object& entity ) {
		Target target;
		const auto& own = entity.hasComponent<uf::ObjectBehavior::Metadata>() ? entity.getComponent<uf::ObjectBehavior::Metadata>().system.filename : uf::stl::string( "" );
		if ( !own.empty() ) { target.file = own; return target; }
		for ( uf::Entity* at = entity.hasParent() ? &entity.getParent() : NULL; at; at = at->hasParent() ? &at->getParent() : NULL ) {
			if ( !at->hasComponent<pod::Graph>() ) continue;
			auto& graph = at->getComponent<pod::Graph>();
			for ( auto& node : graph.nodes ) if ( node.entity == &entity ) {
				const auto& file = at->hasComponent<uf::ObjectBehavior::Metadata>() ? at->getComponent<uf::ObjectBehavior::Metadata>().system.filename : uf::stl::string( "" );
				if ( file.empty() ) { target.why = "its graph has no file"; return target; }
				target.file = file;
				target.node = node.name;
				target.owner = (uf::Object*) at;
				target.prefix = { "metadata", "graph", "tags", node.name };
				return target;
			}
		}
		target.why = "it has no file (made by the game, or a map's)";
		return target;
	}
	// what was changed, written into the files where they say it (their comments and layout kept); what could not be, said
	uf::stl::string save() {
		uf::stl::unordered_map<uf::stl::string, uf::stl::string> texts; // by file
		uf::stl::vector<uf::stl::string> said;
		uf::stl::vector<size_t> saved;
		auto& scene = uf::scene::getCurrentScene();
		for ( auto& [ uid, edit ] : ::edits ) {
			auto* entity = (uf::Object*) scene.findByUid( uid );
			if ( !entity ) { saved.emplace_back( uid ); continue; } // (gone)
			const auto target = ::targetOf( *entity );
			if ( target.file.empty() ) { said.emplace_back( FMT_FORMAT( "{}: not saved, {}", entity->getName(), target.why ) ); continue; }
			if ( !uf::vfs::isPhysical( target.file ) ) { said.emplace_back( FMT_FORMAT( "{}: not saved, {} is in an archive", entity->getName(), target.file ) ); continue; }
			if ( !texts.count( target.file ) ) {
				uf::stl::vector<uint8_t> bytes;
				if ( !uf::vfs::read( target.file, bytes ) ) { said.emplace_back( FMT_FORMAT( "{}: not saved, {} cannot be read", entity->getName(), target.file ) ); continue; }
				texts[target.file] = uf::stl::string( bytes.begin(), bytes.end() );
			}
			auto& text = texts[target.file];
			bool ok = true;
			auto put = [&]( uf::stl::vector<uf::stl::string> path, const ext::json::Value& value ) {
				path.insert( path.begin(), target.prefix.begin(), target.prefix.end() );
				ok = uf::editor::patch( text, path, uf::editor::dump( value ) ) && ok;
			};
			// a node's tag is the whole of what its name is given: one that a pattern gave it is copied in first, or it would lose it
			if ( target.owner && target.owner->hasComponent<uf::Serializer>() ) {
				auto tags = target.owner->getComponent<uf::Serializer>()["graph"]["tags"];
				if ( !ext::json::isObject( tags ) || !tags.contains( target.node ) ) {
					auto matched = ext::json::find( target.node, tags );
					if ( ext::json::isObject( matched ) ) put( {}, matched );
				}
			}
			if ( edit.moved && entity->hasComponent<pod::Transform<>>() ) {
				const auto& transform = entity->getComponent<pod::Transform<>>();
				put( { "transform", "position" }, uf::vector::encode( transform.position ) );
				if ( transform.scale != edit.transform.scale ) put( { "transform", "scale" }, uf::vector::encode( transform.scale ) );
				// as an axis and an angle, which wins over an orientation wherever that is (the file, or what it imports)
				if ( transform.orientation != edit.transform.orientation ) {
					const auto& q = transform.orientation;
					const float angle = 2.0f * std::acos( std::clamp( (float) q.w, -1.0f, 1.0f ) );
					const float s = std::sqrt( std::max( 0.0f, 1.0f - (float) ( q.w * q.w ) ) );
					const pod::Vector3f axis = s > 1.0e-5f ? pod::Vector3f{ q.x / s, q.y / s, q.z / s } : pod::Vector3f{ 0, 1, 0 };
					ext::json::Value rotation;
					rotation["axis"] = uf::vector::encode( axis );
					rotation["angle"] = angle;
					put( { "transform", "rotation" }, rotation );
				}
			}
			if ( !edit.paths.empty() && !target.node.empty() ) said.emplace_back( FMT_FORMAT( "{}: its metadata is not saved (a graph's node: only where it is)", entity->getName() ) );
			else for ( const auto& path : edit.paths ) {
				uf::stl::vector<uf::stl::string> full = { "metadata" };
				full.insert( full.end(), path.begin(), path.end() );
				put( full, ::get( *entity, full ) );
			}
			if ( !ok ) { said.emplace_back( FMT_FORMAT( "{}: not saved, {} is not what was expected", entity->getName(), target.file ) ); texts.erase( target.file ); continue; }
			saved.emplace_back( uid );
		}
		for ( auto& [ file, text ] : texts ) {
			if ( uf::vfs::write( file, text.data(), text.size() ) != text.size() ) said.emplace_back( FMT_FORMAT( "{} could not be written", file ) );
			else said.emplace_back( FMT_FORMAT( "wrote {}", file ) );
		}
		for ( auto uid : saved ) ::edits.erase( uid );
		uf::stl::string out;
		for ( auto& line : said ) out += ( out.empty() ? "" : "\n" ) + line;
		return out.empty() ? "nothing to save" : out;
	}
	uf::stl::string saveStatus;

	float BAR = 34.0f; // the bar's height, as it was last drawn
	float side() { return 300.0f * uf::gui::scale(); } // a panel's width to begin with
	// a panel is sized again when the Gui scale changes (until then it is as wide as it was dragged)
	ImGuiCond sizing( float& at ) { const bool changed = at != uf::gui::scale(); at = uf::gui::scale(); return changed ? ImGuiCond_Always : ImGuiCond_FirstUseEver; }

	// the scene's entities by parent, from the graph's snapshot (what is ticked and drawn)
	void tree() {
		auto& io = ImGui::GetIO();
		ImGui::SetNextWindowPos( ImVec2( 0, BAR ), ImGuiCond_Always );
		static float sizedAt = 0.0f;
		ImGui::SetNextWindowSize( ImVec2( ::side(), io.DisplaySize.y - BAR ), ::sizing( sizedAt ) );
		ImGui::SetNextWindowSizeConstraints( ImVec2( 160 * uf::gui::scale(), io.DisplaySize.y - BAR ), ImVec2( io.DisplaySize.x * 0.5f, io.DisplaySize.y - BAR ) );
		ImGui::Begin( "Scene", NULL, ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings );
		static uf::stl::string filter;
		ImGui::SetNextItemWidth( -1 );
		ImGui::InputTextWithHint( "##filter", "filter", &filter );

		auto& scene = uf::scene::getCurrentScene();
		auto graph = scene.getGraph();
		uf::stl::unordered_map<const uf::Entity*, uf::stl::vector<uf::Object*>> children;
		for ( auto* entity : graph ) if ( entity != &scene && entity != ::entity ) children[entity->hasParent() ? &entity->getParent() : NULL].emplace_back( (uf::Object*) entity );
		auto* chosen = ::selection();
		// open the way to what was picked in the world, once
		static size_t revealed = 0;
		uf::stl::unordered_set<const uf::Entity*> path;
		if ( chosen && revealed != chosen->getUid() ) for ( const uf::Entity* at = chosen; at && at->hasParent(); at = &at->getParent() ) path.insert( &at->getParent() );
		auto label = []( uf::Object& entity ) { return FMT_FORMAT( "{}##{}", entity.getName(), entity.getUid() ); };

		// (a deep tree scrolls across, and goes in less far a level)
		ImGui::BeginChild( "##entities", ImVec2( 0, 0 ), false, ImGuiWindowFlags_HorizontalScrollbar );
		ImGui::PushStyleVar( ImGuiStyleVar_IndentSpacing, 10.0f * uf::gui::scale() );
		if ( !filter.empty() ) {
			// what is named so, in a list
			const auto needle = uf::string::lowercase( filter );
			uf::stl::vector<uf::Object*> found;
			for ( auto* entity : graph ) if ( entity != &scene && entity != ::entity && uf::string::lowercase( entity->getName() ).find( needle ) != uf::stl::string::npos ) found.emplace_back( (uf::Object*) entity );
			ImGuiListClipper clipper;
			clipper.Begin( (int) found.size() );
			while ( clipper.Step() ) for ( int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i ) {
				if ( ImGui::Selectable( label( *found[i] ).c_str(), found[i] == chosen ) ) ::choose( found[i] );
			}
		} else {
			std::function<void( uf::Object& )> node = [&]( uf::Object& entity ) {
				auto it = children.find( &entity );
				const bool leaf = it == children.end();
				ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick; // (as wide as its name: a deep one widens the tree to scroll across)
				if ( leaf ) flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
				if ( &entity == chosen ) flags |= ImGuiTreeNodeFlags_Selected;
				if ( path.count( &entity ) ) ImGui::SetNextItemOpen( true );
				const bool open = ImGui::TreeNodeEx( label( entity ).c_str(), flags );
				if ( ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen() ) ::choose( &entity );
				if ( &entity == chosen && revealed != entity.getUid() ) { ImGui::SetScrollHereY(); revealed = entity.getUid(); }
				if ( leaf || !open ) return;
				for ( auto* child : it->second ) node( *child );
				ImGui::TreePop();
			};
			if ( auto it = children.find( &scene ); it != children.end() ) for ( auto* entity : it->second ) node( *entity );
		}
		ImGui::PopStyleVar();
		ImGui::EndChild();
		ImGui::End();
	}

	// a value's widget, true when it was changed (in place)
	bool field( const uf::stl::string& key, ext::json::Value& value ) {
		const char* label = key.c_str();
		if ( value.is<bool>() ) { bool v = value.as<bool>(); if ( !ImGui::Checkbox( label, &v ) ) return false; value = v; return true; }
		if ( value.is<int64_t>( true ) ) { int v = value.as<int>(); if ( !ImGui::DragInt( label, &v ) ) return false; value = v; return true; }
		if ( value.is<double>( true ) ) {
			float v = value.as<float>();
			if ( !ImGui::DragFloat( label, &v, std::max( 0.001f, std::fabs( v ) * 0.01f ), 0, 0, "%.4g" ) ) return false;
			value = v;
			return true;
		}
		if ( value.is<uf::stl::string>() ) { auto v = value.as<uf::stl::string>(); if ( !ImGui::InputText( label, &v ) ) return false; value = v; return true; }
		// a vector or a colour on one line
		if ( ext::json::isArray( value ) && 2 <= value.size() && value.size() <= 4 ) {
			bool numbers = true;
			ext::json::forEach( value, [&]( const ext::json::Value& member ) { numbers = numbers && member.is<double>(); } );
			if ( numbers ) {
				float v[4] = {};
				for ( size_t i = 0; i < value.size(); ++i ) v[i] = value[i].as<float>();
				const auto lower = uf::string::lowercase( key );
				const bool colour = lower.find( "color" ) != uf::stl::string::npos || lower.find( "colour" ) != uf::stl::string::npos;
				bool changed = false;
				if ( colour && value.size() == 3 ) changed = ImGui::ColorEdit3( label, v, ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR );
				else if ( colour && value.size() == 4 ) changed = ImGui::ColorEdit4( label, v, ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR );
				else if ( value.size() == 2 ) changed = ImGui::DragFloat2( label, v, 0.01f, 0, 0, "%.4g" );
				else if ( value.size() == 3 ) changed = ImGui::DragFloat3( label, v, 0.01f, 0, 0, "%.4g" );
				else changed = ImGui::DragFloat4( label, v, 0.01f, 0, 0, "%.4g" );
				if ( !changed ) return false;
				for ( size_t i = 0; i < value.size(); ++i ) value[i] = v[i];
				return true;
			}
		}
		return false;
	}
	// the metadata's tree, objects and arrays opened as nodes; `path` where it is, `changed` called with the path of what was changed
	void members( ext::json::Value& value, uf::stl::vector<uf::stl::string>& path, const std::function<void( const uf::stl::vector<uf::stl::string>& )>& changed ) {
		auto one = [&]( const uf::stl::string& key, ext::json::Value& member ) {
			path.emplace_back( key );
			ImGui::PushID( key.c_str() );
			const bool branch = ext::json::isObject( member ) || ( ext::json::isArray( member ) && !( 2 <= member.size() && member.size() <= 4 && member[0].is<double>() ) );
			if ( branch ) {
				if ( ImGui::TreeNodeEx( key.c_str(), 0, "%s%s", key.c_str(), ext::json::isArray( member ) ? FMT_FORMAT( " [{}]", member.size() ).c_str() : "" ) ) {
					::members( member, path, changed );
					ImGui::TreePop();
				}
			} else if ( ext::json::isNull( member ) ) {} // (what a behavior wrote nothing to)
			else if ( ::field( key, member ) ) changed( path );
			ImGui::PopID();
			path.pop_back();
		};
		if ( ext::json::isObject( value ) ) {
			ext::json::forEach( value, [&]( const uf::stl::string& key, ext::json::Value& member ) { if ( path.empty() && key == "system" ) return; one( key, member ); } );
		} else if ( ext::json::isArray( value ) ) {
			const size_t shown = std::min<size_t>( value.size(), 64 );
			for ( size_t i = 0; i < shown; ++i ) one( std::to_string( i ), value[i] );
			if ( shown < value.size() ) ImGui::TextDisabled( "%zu more", value.size() - shown );
		}
	}

	// the selection's name, file, transform and metadata, to change
	void inspector() {
		auto& io = ImGui::GetIO();
		ImGui::SetNextWindowPos( ImVec2( io.DisplaySize.x, BAR ), ImGuiCond_Always, ImVec2( 1, 0 ) );
		static float sizedAt = 0.0f;
		ImGui::SetNextWindowSize( ImVec2( ::side() * 1.15f, io.DisplaySize.y - BAR ), ::sizing( sizedAt ) );
		ImGui::SetNextWindowSizeConstraints( ImVec2( 200 * uf::gui::scale(), io.DisplaySize.y - BAR ), ImVec2( io.DisplaySize.x * 0.5f, io.DisplaySize.y - BAR ) );
		ImGui::Begin( "Inspector", NULL, ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings );
		auto* chosen = ::selection();
		if ( !chosen ) {
			ImGui::TextWrapped( "Nothing selected: click something in the world, or in the scene's tree." );
			ImGui::End();
			return;
		}
		auto& entity = *chosen;
		// what it says now (a behavior keeps its own copy of what it was given), on being picked
		static size_t shown = 0;
		if ( shown != entity.getUid() ) { shown = entity.getUid(); entity.callHook( "object:Serialize.%UID%" ); }

		ImGui::Text( "%s", entity.getName().c_str() );
		ImGui::SameLine();
		ImGui::TextDisabled( "uid %zu", entity.getUid() );
		const uf::stl::string file = entity.hasComponent<uf::ObjectBehavior::Metadata>() ? entity.getComponent<uf::ObjectBehavior::Metadata>().system.filename : "";
		ImGui::TextDisabled( "%s", file.empty() ? "(no file of its own)" : file.c_str() );
		auto it = ::edits.find( entity.getUid() );
		ImGui::BeginDisabled( it == ::edits.end() );
		if ( ImGui::Button( "Revert" ) ) ::revert( entity );
		ImGui::EndDisabled();
		ImGui::Separator();

		if ( entity.hasComponent<pod::Transform<>>() && ImGui::CollapsingHeader( "Transform", ImGuiTreeNodeFlags_DefaultOpen ) ) {
			auto& transform = entity.getComponent<pod::Transform<>>();
			const auto before = transform;
			ImGui::DragFloat3( "position", &transform.position.x, 0.01f, 0, 0, "%.3f" );
			// degrees, held while dragged (going back from the rotation jumps about at a right angle)
			static pod::Vector3f degrees = {};
			static bool turning = false;
			if ( !turning ) degrees = uf::editor::eulerOf( transform.orientation ) * ( 180.0f / PI );
			if ( ImGui::DragFloat3( "rotation", &degrees.x, 0.25f, 0, 0, "%.2f" ) ) transform.orientation = uf::editor::orientationOf( degrees * ( PI / 180.0f ) );
			turning = ImGui::IsItemActive();
			ImGui::DragFloat3( "scale", &transform.scale.x, 0.01f, 0, 0, "%.3f" );
			// (a body follows what is written to its entity, see uf::physics::sync)
			if ( before.position != transform.position || before.scale != transform.scale || before.orientation != transform.orientation ) {
				const bool first = !::edits.count( entity.getUid() );
				auto& made = ::edited( entity );
				if ( first ) made.transform = before;
				made.moved = true;
			}
		}
		if ( entity.hasComponent<uf::Serializer>() && ImGui::CollapsingHeader( "Metadata", ImGuiTreeNodeFlags_DefaultOpen ) ) {
			auto& metadata = (ext::json::Value&) entity.getComponent<uf::Serializer>();
			uf::stl::vector<uf::stl::string> path;
			// (what it was is kept before the first change: a copy, since the widget has already changed it)
			ext::json::Value was = ::edits.count( entity.getUid() ) ? ext::json::Value() : metadata;
			::members( metadata, path, [&]( const uf::stl::vector<uf::stl::string>& where ) {
				const bool first = !::edits.count( entity.getUid() );
				auto& made = ::edited( entity );
				if ( first ) made.metadata = was;
				if ( std::find( made.paths.begin(), made.paths.end(), where ) == made.paths.end() ) made.paths.emplace_back( where );
				entity.callHook( "object:Deserialize.%UID%" );
			});
		}
		ImGui::End();
	}

	void bar() {
		auto& io = ImGui::GetIO();
		ImGui::SetNextWindowPos( ImVec2( 0, 0 ) );
		ImGui::SetNextWindowSize( ImVec2( io.DisplaySize.x, 0 ) );
		ImGui::Begin( "##editor", NULL, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings );
		ImGui::TextUnformatted( ::sceneName().c_str() );
		ImGui::SameLine( 0, 24 );
		auto& paused = uf::physics::time::paused;
		if ( ImGui::Button( paused ? "Play" : "Pause" ) ) { paused = !paused; uf::physics::time::steps = 0; }
		ImGui::SameLine();
		ImGui::BeginDisabled( !paused );
		if ( ImGui::Button( "Step" ) ) ++uf::physics::time::steps;
		ImGui::EndDisabled();
		ImGui::SameLine( 0, 24 );
		ImGui::Text( "%s  %.2f s", paused ? "paused" : "running", uf::physics::time::current );
		ImGui::SameLine( 0, 24 );
		ImGui::BeginDisabled( ::edits.empty() );
		if ( ImGui::Button( ::edits.empty() ? "Save" : FMT_FORMAT( "Save ({})", ::edits.size() ).c_str() ) ) ::saveStatus = ::save();
		ImGui::EndDisabled();
		if ( !::saveStatus.empty() ) {
			ImGui::SameLine();
			const auto first = ::saveStatus.substr( 0, ::saveStatus.find( '\n' ) );
			ImGui::TextDisabled( "%s%s", first.c_str(), first.size() < ::saveStatus.size() ? " (...)" : "" );
			if ( ImGui::IsItemHovered() ) ImGui::SetTooltip( "%s", ::saveStatus.c_str() );
		}
		const char* hint = "F1 leaves";
		ImGui::SameLine( ImGui::GetWindowWidth() - ImGui::CalcTextSize( hint ).x - ImGui::GetStyle().WindowPadding.x );
		ImGui::TextDisabled( "%s", hint );
		::BAR = ImGui::GetWindowHeight();
		ImGui::End();
	}

	uf::stl::string status() {
		const auto eye = uf::editor::transformOf( ::orbit ).position;
		auto* chosen = ::selection();
		return FMT_FORMAT( "editing={} paused={} steps={} sim={:.3f} eye={:.2f},{:.2f},{:.2f} pivot={:.2f},{:.2f},{:.2f} yaw={:.1f} pitch={:.1f} distance={:.2f} unsaved={} selected={}:{}", uf::editor::editing(), uf::physics::time::paused, uf::physics::time::steps, uf::physics::time::current,
			eye.x, eye.y, eye.z, ::orbit.pivot.x, ::orbit.pivot.y, ::orbit.pivot.z, ::orbit.yaw * 180.0f / PI, ::orbit.pitch * 180.0f / PI, ::orbit.distance, ::edits.size(), chosen ? chosen->getUid() : 0, chosen ? chosen->getName() : uf::stl::string( "" ) );
	}
}

bool uf::editor::editing() { return ::looking.load() != NULL; }
uf::Object* uf::editor::camera() { return ::looking.load(); }

void uf::editor::open( bool on ) {
	if ( on == editing() ) return;
	if ( !on ) {
		::looking = NULL;
		uf::physics::time::paused = false;
		uf::physics::time::steps = 0;
		--ext::imgui::menus;
		return;
	}
	if ( uf::scene::scenes.empty() ) return;
	auto& scene = uf::scene::getCurrentScene();
	if ( !::entity ) {
		::entity = new uf::Object;
		::entity->setName( "Editor" );
		::entity->setUid();
	}
	// from where the player looks, at what it looks at
	auto& player = scene.getPlayer();
	pod::Transform<> eye = {};
	if ( player.hasComponent<uf::Camera>() ) eye = uf::transform::flatten( player.getComponent<uf::Camera>().getTransform() );
	else if ( player.hasComponent<pod::Transform<>>() ) eye = uf::transform::flatten( player.getComponent<pod::Transform<>>() );
	if ( player.hasComponent<uf::Serializer>() ) {
		auto settings = player.getComponent<uf::Serializer>()["camera"]["settings"];
		::lens.fov = settings["fov"].as<float>( ::lens.fov * 180.0f / PI ) * PI / 180.0f;
		::lens.clip = uf::vector::decode( settings["clip"], ::lens.clip );
	}
	const auto forward = uf::transform::axes( eye ).forward;
	float distance = 5.0f;
	if ( scene.hasComponent<pod::World>() ) {
		const pod::PhysicsBody* self = player.hasComponent<pod::PhysicsBody>() ? &player.getComponent<pod::PhysicsBody>() : NULL; // (the eye is in it)
		const auto hit = uf::physics::rayCast( pod::Ray{ eye.position, forward }, uf::physics::getWorld(), self, 64.0f, pod::Collider::CATEGORY_ALL );
		if ( hit.hit ) distance = std::clamp( hit.contact.penetration, 1.0f, 64.0f );
	}
	::orbit = uf::editor::orbitOf( eye.position, forward, distance );
	::place();
	::drag = Drag::NONE;
	::mouseSeen = false;
	::looking = ::entity;
	uf::physics::time::paused = true;
	uf::physics::time::steps = 0;
	++ext::imgui::menus;
}

void uf::editor::initialize() {
	uf::hooks.addHook( "gui:IMGUI.tick", [](){
		if ( !uf::editor::editing() || uf::scene::scenes.empty() ) return;
		::bar();
		::tree();
		::inspector();
	});
	uf::console::registerCommand( "editor", "The scene editor (F1 when engine.editor.enabled): editor [on|off|toggle] | play | pause | step [n] | view front|back|left|right|top|bottom | orbit <yaw> <pitch> (degrees) | zoom <factor> | select <uid> | pick <x> <y> (window pixels) | project <uid> (where it is in the window) | frame (the selection) | pivot <x> <y> <z> | get <path> | set <path> <json> (the selection's: transform/position, metadata/light/power, ...) | revert | save (what was changed, into the files)", []( const uf::stl::vector<uf::stl::string>& arguments ) -> uf::stl::string {
		const uf::stl::string verb = arguments.empty() ? "" : arguments[0];
		if ( verb == "on" || verb == "off" || verb == "toggle" ) uf::editor::open( verb == "toggle" ? !uf::editor::editing() : verb == "on" );
		else if ( !verb.empty() && !uf::editor::editing() ) return "error: not editing (editor on)";
		else if ( verb == "play" ) { uf::physics::time::paused = false; uf::physics::time::steps = 0; }
		else if ( verb == "pause" ) uf::physics::time::paused = true;
		else if ( verb == "step" ) { uf::physics::time::paused = true; uf::physics::time::steps += arguments.size() > 1 ? std::max( 1, std::atoi( arguments[1].c_str() ) ) : 1; }
		else if ( verb == "view" ) { if ( arguments.size() < 2 || !::view( arguments[1] ) ) return "invalid invocation: editor view front|back|left|right|top|bottom"; }
		else if ( verb == "orbit" && arguments.size() >= 3 ) { ::orbit.yaw += (float) std::atof( arguments[1].c_str() ) * PI / 180.0f; ::orbit.pitch = std::clamp( ::orbit.pitch + (float) std::atof( arguments[2].c_str() ) * PI / 180.0f, -PITCH, PITCH ); }
		else if ( verb == "zoom" && arguments.size() >= 2 ) ::orbit.distance *= (float) std::atof( arguments[1].c_str() );
		else if ( verb == "select" && arguments.size() >= 2 ) {
			auto* entity = uf::scene::getCurrentScene().findByUid( std::atoi( arguments[1].c_str() ) );
			::choose( entity ? (uf::Object*) entity : NULL );
		}
		else if ( verb == "frame" ) ::frame();
		else if ( verb == "save" ) return ( ::saveStatus = ::save() );
		else if ( verb == "get" || verb == "set" || verb == "revert" ) {
			auto* chosen = ::selection();
			if ( !chosen ) return "error: nothing selected";
			if ( verb == "revert" ) { ::revert( *chosen ); return "reverted"; }
			if ( arguments.size() < 2 ) return "invalid invocation: editor get <path> | editor set <path> <json> (path: transform/position, metadata/light/power, ...)";
			const auto path = ::pathOf( arguments[1] );
			if ( verb == "get" ) return uf::editor::dump( ::get( *chosen, path ) );
			uf::stl::string text;
			for ( size_t i = 2; i < arguments.size(); ++i ) text += ( i > 2 ? " " : "" ) + arguments[i];
			if ( !ext::json::Value::accept( text ) ) return "error: not JSON: " + text;
			ext::json::Value value;
			ext::json::decode( value, text );
			if ( !::set( *chosen, path, value ) ) return "error: cannot set " + arguments[1];
			return uf::editor::dump( ::get( *chosen, path ) );
		}
		else if ( verb == "pivot" && arguments.size() >= 4 ) ::orbit.pivot = { (float) std::atof( arguments[1].c_str() ), (float) std::atof( arguments[2].c_str() ), (float) std::atof( arguments[3].c_str() ) };
		else if ( verb == "pick" && arguments.size() >= 3 ) ::choose( ::pick( { std::atoi( arguments[1].c_str() ), std::atoi( arguments[2].c_str() ) } ) );
		// where the camera's matrices put an entity in the window (to click it)
		else if ( verb == "project" && arguments.size() >= 2 ) {
			auto* entity = uf::scene::getCurrentScene().findByUid( std::atoi( arguments[1].c_str() ) );
			if ( !entity || !entity->hasComponent<pod::Transform<>>() ) return "error: no such entity";
			auto position = uf::transform::flatten( entity->getComponent<pod::Transform<>>() ).position;
			if ( entity->hasComponent<pod::PhysicsBody>() ) { const auto& bounds = entity->getComponent<pod::PhysicsBody>().bounds; position = ( bounds.min + bounds.max ) * 0.5f; }
			auto& camera = ::entity->getComponent<uf::Camera>();
			const auto clip = uf::matrix::multiply( uf::matrix::multiply( camera.getProjection(), camera.getView() ), pod::Vector4f{ position.x, position.y, position.z, 1.0f }, true );
			const auto size = ::viewport();
			return FMT_FORMAT( "at {} {} ndc {:.3f} {:.3f} depth {:.4f}", (int) ( ( clip.x + 1.0f ) * 0.5f * size.x ), (int) ( ( clip.y + 1.0f ) * 0.5f * size.y ), clip.x, clip.y, clip.z );
		}
		else if ( !verb.empty() ) return "invalid invocation: editor [on|off|toggle] | play | pause | step [n] | view <side> | orbit <yaw> <pitch> | zoom <factor> | select <uid> | pick <x> <y> | project <uid> | frame | pivot <x> <y> <z> | get <path> | set <path> <json> | revert | save";
		if ( uf::editor::editing() ) ::place();
		return ::status();
	});
}
void uf::editor::tick() {
	if ( ::pressed( uf::inputs::kbm::states::F1 ) && uf::editor::enabled ) uf::editor::open( !uf::editor::editing() );
	if ( !uf::editor::editing() ) return;
	if ( uf::scene::scenes.empty() ) return;
	::control();
	::place();
	::grid();
	::marks();
}
void uf::editor::terminate() {
	uf::editor::open( false );
	delete ::entity;
	::entity = NULL;
}
#else
bool uf::editor::editing() { return false; }
uf::Object* uf::editor::camera() { return NULL; }
void uf::editor::open( bool ) {}
void uf::editor::initialize() {}
void uf::editor::tick() {}
void uf::editor::terminate() {}
#endif
