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
#include <uf/engine/gizmo/gizmo.h>
#include <uf/engine/gui/panel.h>
#include <uf/utils/math/physics/common.h>
#include <uf/utils/math/physics/draw.h>
#include <uf/utils/io/vfs.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/ext.h>
#include <uf/ext/imgui/imgui.h>
#if UF_USE_VULKAN
	#include <uf/ext/vulkan/rendermodes/deferred.h>
#endif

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
	uf::gizmo::Gizmo gizmo;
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
	uf::Object* selection();
	pod::Vector3f placeOf( uf::Object& entity );
	uf::gizmo::View view();
	void handle( const pod::Vector2i& at, bool panel, bool snapping );
	struct State;
	void step( bool back );
	void commit();
	void begin( uf::Object& entity, const State* was = NULL );
	void touched( bool moved, const uf::stl::vector<uf::stl::string>* path );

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
		const bool panel = ext::imgui::capturingMouse || uf::gui::hovering(); // (a drag that started on the world goes on over a panel)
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

		// a press on the selection's handles drags them, else a left click on the world picks what is under it (nothing: none); W, E and R move, turn and size
		::handle( at, panel, ctrl );
		if ( !uf::inputs::focused() ) {
			if ( ::pressed( Z ) && ctrl ) ::step( !shift );
			if ( ::pressed( Y ) && ctrl ) ::step( false );
			if ( ::pressed( W ) ) ::gizmo.mode = uf::gizmo::Mode::MOVE;
			if ( ::pressed( E ) ) ::gizmo.mode = uf::gizmo::Mode::TURN;
			if ( ::pressed( R ) ) ::gizmo.mode = uf::gizmo::Mode::SIZE;
		}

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
	// the camera as the handles see it, in the window's pixels
	uf::gizmo::View view() {
		uf::gizmo::View view;
		view.eye = uf::editor::transformOf( ::orbit );
		view.fov = ::lens.fov;
		view.aspect = ::aspect();
		view.size = ::viewport();
		return view;
	}
	pod::Ray rayAt( const pod::Vector2i& at ) { return ::view().ray( { at.x + 0.5f, at.y + 0.5f } ); }
	pod::Vector3f onScreen( const pod::Vector3f& point ) { return ::view().project( point ); }
	// what can be picked by where it is, having no body to hit: what the scene has that is not the Gui, the camera or the scene
	// the joints of the scene's skeletons (shown as bones when one is selected, not as marks), as of this frame
	uf::stl::unordered_set<const uf::Entity*> joints;
	void findJoints() {
		::joints.clear();
		auto& scene = uf::scene::getCurrentScene();
		for ( auto* entity : scene.getGraph() ) {
			if ( !entity->hasComponent<pod::Graph>() ) continue;
			auto& graph = entity->getComponent<pod::Graph>();
			if ( graph.skins.empty() ) continue;
			auto& storage = uf::graph::getStorage( graph );
			for ( auto& name : graph.skins ) for ( auto index : storage.skins[name].joints ) if ( 0 <= index && index < (int32_t) graph.nodes.size() && graph.nodes[index].entity ) ::joints.insert( graph.nodes[index].entity );
		}
	}
	template<typename F> void bodiless( F each ) {
		auto& scene = uf::scene::getCurrentScene();
		for ( auto* entity : scene.getGraph() ) {
			auto* object = (uf::Object*) entity;
			if ( object == &scene || object == ::entity || object->hasComponent<pod::PhysicsBody>() || !object->hasComponent<pod::Transform<>>() || object->hasComponent<uf::gui::Root>() || ::joints.count( object ) ) continue;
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
		// a skinned model by its bones: it has no body to hit, its skin is where its joints put it
		float boned = 10.0f * uf::gui::scale();
		const auto view = ::view();
		const pod::Vector2f mouse = { at.x + 0.5f, at.y + 0.5f };
		for ( auto* owner : scene.getGraph() ) {
			if ( !owner->hasComponent<pod::Graph>() ) continue;
			auto& graph = owner->getComponent<pod::Graph>();
			if ( graph.skins.empty() ) continue;
			auto& storage = uf::graph::getStorage( graph );
			for ( auto& name : graph.skins ) for ( auto index : storage.skins[name].joints ) {
				if ( index < 0 || index >= (int32_t) graph.nodes.size() ) continue;
				const auto& node = graph.nodes[index];
				if ( !node.entity || node.parent < 0 || node.parent >= (int32_t) graph.nodes.size() || !graph.nodes[node.parent].entity ) continue;
				const auto head = ::placeOf( *graph.nodes[node.parent].entity ), tail = ::placeOf( *node.entity );
				const auto a = view.project( head ), b = view.project( tail );
				if ( a.z <= 0.0f || b.z <= 0.0f ) continue;
				const pod::Vector2f ab = { b.x - a.x, b.y - a.y };
				const float span = ab.x * ab.x + ab.y * ab.y;
				const float t = span > 1.0e-6f ? std::clamp( ( ( mouse.x - a.x ) * ab.x + ( mouse.y - a.y ) * ab.y ) / span, 0.0f, 1.0f ) : 0.0f;
				const float off = std::hypot( a.x + ab.x * t - mouse.x, a.y + ab.y * t - mouse.y );
				const float away = uf::vector::norm( head + ( tail - head ) * t - ray.origin );
				if ( off < boned && away < nearest ) { boned = off; picked = (uf::Object*) owner; nearest = away; }
			}
		}
		return picked;
	}
	// the skeleton of what is selected (a skinned model, one of its meshes or bones): each joint with the joint it hangs from
	struct Bone { uf::Object* joint = NULL; uf::Object* parent = NULL; };
	uf::stl::vector<Bone> skeleton;
	uf::Object* hoveredJoint = NULL;
	void findSkeleton() {
		::skeleton.clear();
		auto* chosen = ::selection();
		if ( !chosen ) return;
		pod::Graph* graph = NULL;
		if ( chosen->hasComponent<pod::Graph>() ) graph = &chosen->getComponent<pod::Graph>(); else uf::graph::nodeOf( *chosen, &graph );
		if ( !graph || graph->skins.empty() ) return;
		auto& storage = uf::graph::getStorage( *graph );
		uf::stl::unordered_set<int32_t> in;
		for ( auto& name : graph->skins ) for ( auto index : storage.skins[name].joints ) in.insert( index );
		for ( auto index : in ) {
			if ( index < 0 || index >= (int32_t) graph->nodes.size() || !graph->nodes[index].entity ) continue;
			const auto& node = graph->nodes[index];
			Bone bone; bone.joint = node.entity;
			if ( in.count( node.parent ) && graph->nodes[node.parent].entity ) bone.parent = graph->nodes[node.parent].entity;
			::skeleton.emplace_back( bone );
		}
	}
	pod::Vector3f placeOf( uf::Object& entity ) { return uf::transform::flatten( entity.getComponent<pod::Transform<>>() ).position; }
	// the joint whose dot the mouse is on
	uf::Object* jointAt( const pod::Vector2f& at ) {
		const auto view = ::view();
		uf::Object* nearest = NULL;
		float best = 8.0f * uf::gui::scale();
		for ( auto& bone : ::skeleton ) {
			const auto p = view.project( ::placeOf( *bone.joint ) );
			if ( p.z <= 0.0f ) continue;
			const float d = std::hypot( p.x - at.x, p.y - at.y );
			if ( d < best ) { best = d; nearest = bone.joint; }
		}
		return nearest;
	}
	// over everything (a bone inside a body is seen): a diamond from a joint to each it holds, a dot at each joint; the selected one's orange, the hovered yellow
	void drawSkeleton() {
		if ( ::skeleton.empty() ) return;
		const auto view = ::view();
		const float toGui = (float) uf::renderer::settings::width / ::viewport().x / uf::gui::scale();
		auto* chosen = ::selection();
		const pod::Vector4f plain = { 0.6f, 0.7f, 0.9f, 0.85f }, picked = { 1.0f, 0.55f, 0.1f, 1.0f }, lit = { 1.0f, 0.85f, 0.2f, 1.0f };
		auto colourOf = [&]( const uf::Object* joint ) { return joint == chosen ? picked : joint == ::hoveredJoint ? lit : plain; };
		for ( auto& bone : ::skeleton ) {
			if ( !bone.parent ) continue;
			const auto a = view.project( ::placeOf( *bone.parent ) ), b = view.project( ::placeOf( *bone.joint ) );
			if ( a.z <= 0.0f || b.z <= 0.0f ) continue;
			const pod::Vector2f head = { a.x * toGui, a.y * toGui }, tail = { b.x * toGui, b.y * toGui };
			const pod::Vector2f along = tail - head;
			const float length = std::sqrt( along.x * along.x + along.y * along.y );
			if ( length < 1.0f ) continue;
			const pod::Vector2f side = pod::Vector2f{ -along.y, along.x } * ( std::clamp( length * 0.12f, 1.5f, 7.0f ) / length );
			const pod::Vector2f waist = head + along * 0.15f;
			auto colour = colourOf( bone.parent ); // (a bone is its head joint's)
			auto fill = colour; fill.w = 0.25f;
			uf::gui::quad( head, waist + side, tail, waist - side, fill );
			uf::gui::line( head, waist + side, 1.5f, colour ); uf::gui::line( waist + side, tail, 1.5f, colour );
			uf::gui::line( tail, waist - side, 1.5f, colour ); uf::gui::line( waist - side, head, 1.5f, colour );
		}
		for ( auto& bone : ::skeleton ) {
			const auto p = view.project( ::placeOf( *bone.joint ) );
			if ( p.z <= 0.0f ) continue;
			const float r = bone.joint == chosen || bone.joint == ::hoveredJoint ? 4.0f : 3.0f;
			uf::gui::rect( { p.x * toGui - r, p.y * toGui - r, r * 2.0f, r * 2.0f }, colourOf( bone.joint ) );
		}
	}

	// the selection's transform in the world, and back to its own (under its parent)
	pod::Transform<> worldOf( uf::Object& entity ) { return uf::transform::flatten( entity.getComponent<pod::Transform<>>() ); }
	void put( uf::Object& entity, const pod::Transform<>& world ) {
		auto& local = entity.getComponent<pod::Transform<>>();
		if ( !local.reference ) { local.position = world.position; local.orientation = world.orientation; local.scale = world.scale; return; }
		const auto parent = uf::transform::flatten( *local.reference );
		const auto inverse = uf::quaternion::inverse( parent.orientation );
		local.position = uf::quaternion::rotate( inverse, world.position - parent.position ) / parent.scale;
		local.orientation = uf::quaternion::normalize( uf::quaternion::multiply( inverse, world.orientation ) );
		local.scale = world.scale / parent.scale;
	}
	struct Edits;
	Edits& edited( uf::Object& entity );
	void moved( uf::Object& entity, const pod::Transform<>& before );
	void handle( const pod::Vector2i& mouse, bool panel, bool snapping ) {
		using namespace uf::inputs::kbm::states;
		auto* chosen = ::selection();
		const bool movable = chosen && chosen->hasComponent<pod::Transform<>>();
		const auto view = ::view();
		const pod::Vector2f at = { mouse.x + 0.5f, mouse.y + 0.5f };
		const bool press = ::pressed( Mouse1 );
		if ( ::gizmo.active != uf::gizmo::NONE ) {
			if ( !Mouse1 || !movable ) { uf::gizmo::end( ::gizmo ); ::commit(); return; }
			const auto before = chosen->getComponent<pod::Transform<>>();
			::put( *chosen, uf::gizmo::drag( ::gizmo, view, at, snapping ) );
			::moved( *chosen, before );
			return;
		}
		if ( movable && !panel ) uf::gizmo::hover( ::gizmo, view, ::worldOf( *chosen ), at ); else ::gizmo.hovered = uf::gizmo::NONE;
		::hoveredJoint = panel || ::gizmo.hovered != uf::gizmo::NONE ? NULL : ::jointAt( at );
		if ( !press || panel ) return;
		if ( movable && uf::gizmo::begin( ::gizmo, view, ::worldOf( *chosen ), at ) ) { ::begin( *chosen ); ::touched( true, NULL ); return; }
		if ( ::hoveredJoint ) { ::choose( ::hoveredJoint ); return; }
		::choose( ::pick( mouse ) );
	}

	// the selection in the middle of the view, near enough to fill some of it
	void frame() {
		auto* chosen = ::selection();
		if ( !chosen ) return;
		if ( chosen->hasComponent<pod::PhysicsBody>() ) {
			const auto bounds = impl::computeAABB( chosen->getComponent<pod::PhysicsBody>() );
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
	// a box in a transform's space: its corners turned, scaled and put where it is
	void turnedBox( const pod::AABB& local, const pod::Transform<>& t, const pod::Vector4f& colour ) {
		pod::Vector3f c[8];
		for ( int i = 0; i < 8; ++i ) {
			const pod::Vector3f corner = { i & 1 ? local.max.x : local.min.x, i & 2 ? local.max.y : local.min.y, i & 4 ? local.max.z : local.min.z };
			c[i] = t.position + uf::quaternion::rotate( t.orientation, corner * t.scale );
		}
		const int edges[12][2] = { { 0, 1 }, { 2, 3 }, { 4, 5 }, { 6, 7 }, { 0, 2 }, { 1, 3 }, { 4, 6 }, { 5, 7 }, { 0, 4 }, { 1, 5 }, { 2, 6 }, { 3, 7 } };
		for ( auto& e : edges ) uf::debug::drawLine( c[e[0]], c[e[1]], colour );
	}
	void circle( const pod::Vector3f& centre, const pod::Vector3f& u, const pod::Vector3f& v, float radius, const pod::Vector4f& colour ) {
		const int count = 32;
		for ( int k = 0; k < count; ++k ) {
			const float a = 2.0f * PI * k / count, b = 2.0f * PI * ( k + 1 ) / count;
			uf::debug::drawLine( centre + ( u * std::cos( a ) + v * std::sin( a ) ) * radius, centre + ( u * std::cos( b ) + v * std::sin( b ) ) * radius, colour );
		}
	}
	// a little out from what it is drawn about, or its surfaces hide it (lines on a face fight it for depth)
	pod::AABB grown( const pod::AABB& box ) {
		const pod::Vector3f out = uf::vector::max( ( box.max - box.min ) * 0.02f, pod::Vector3f{ 0.005f, 0.005f, 0.005f } );
		return { box.min - out, box.max + out };
	}
	float grown( float radius ) { return radius * 1.02f + 0.005f; }
	// a body as the physics has it: its shape turned as it is (a mesh's or a hull's by the box of it: its triangles could be a whole map)
	void shape( const pod::PhysicsBody& body, const pod::Vector4f& colour ) {
		for ( const pod::PhysicsBody* part = &body; part; part = part->next ) {
			const auto t = impl::getTransform( *part );
			const auto& collider = part->collider;
			const auto x = uf::quaternion::rotate( t.orientation, pod::Vector3f{ 1, 0, 0 } ), y = uf::quaternion::rotate( t.orientation, pod::Vector3f{ 0, 1, 0 } ), z = uf::quaternion::rotate( t.orientation, pod::Vector3f{ 0, 0, 1 } );
			switch ( collider.type ) {
				case pod::ShapeType::OBB: ::turnedBox( ::grown( pod::AABB{ collider.obb.center - collider.obb.extent, collider.obb.center + collider.obb.extent } ), t, colour ); break;
				case pod::ShapeType::SPHERE: {
					const float r = ::grown( collider.sphere.radius );
					::circle( t.position, x, y, r, colour ); ::circle( t.position, x, z, r, colour ); ::circle( t.position, y, z, r, colour );
				} break;
				case pod::ShapeType::CAPSULE: {
					const auto up = uf::quaternion::rotate( t.orientation, collider.capsule.up );
					const float length = uf::vector::norm( up ), r = ::grown( collider.capsule.radius );
					const auto along = length > 1.0e-6f ? up * ( 1.0f / length ) : y;
					const auto across = std::fabs( uf::vector::dot( along, x ) ) < 0.9f ? uf::vector::normalize( uf::vector::cross( along, x ) ) : uf::vector::normalize( uf::vector::cross( along, z ) );
					const auto other = uf::vector::cross( along, across );
					for ( float end : { 1.0f, -1.0f } ) { ::circle( t.position + up * end, across, other, r, colour ); ::circle( t.position + up * end, along, across, r, colour ); ::circle( t.position + up * end, along, other, r, colour ); }
					for ( const auto& side : { across, other } ) for ( float s : { 1.0f, -1.0f } ) uf::debug::drawLine( t.position + up + side * ( r * s ), t.position - up + side * ( r * s ), colour );
				} break;
				case pod::ShapeType::MESH:
				case pod::ShapeType::CONVEX_HULL:
					if ( collider.mesh.bvh ) { ::turnedBox( ::grown( collider.mesh.bvh->rootBounds ), t, colour ); break; }
					[[fallthrough]];
				default: ::box( ::grown( impl::computeAABB( *part ) ), colour ); break;
			}
		}
	}
	// a node's mesh by its own box (the primitives', in its space), turned as its entity is
	bool meshBox( pod::Graph& graph, const pod::Node& node, const pod::Vector4f& colour ) {
		if ( node.mesh < 0 || node.mesh >= (int32_t) graph.primitives.size() || !node.entity ) return false;
		auto& storage = uf::graph::getStorage( graph );
		auto it = storage.primitives.map.find( graph.primitives[node.mesh] );
		if ( it == storage.primitives.map.end() || it->second.empty() ) return false;
		pod::AABB bounds = { it->second.front().instance.bounds.min, it->second.front().instance.bounds.max };
		for ( const auto& primitive : it->second ) { bounds.min = uf::vector::min( bounds.min, primitive.instance.bounds.min ); bounds.max = uf::vector::max( bounds.max, primitive.instance.bounds.max ); }
		::turnedBox( ::grown( bounds ), uf::transform::flatten( node.entity->getComponent<pod::Transform<>>() ), colour );
		return true;
	}
	// what is selected, as it is: its body's shape, or its mesh's box (a model's: each of its meshes'), or a mark where it is
	void volume( uf::Object& entity, const pod::Vector4f& colour ) {
		if ( entity.hasComponent<pod::PhysicsBody>() ) { ::shape( entity.getComponent<pod::PhysicsBody>(), colour ); return; }
		// a skinned model (or a mesh of one) by its skeleton as it is posed: its meshes' boxes are of the pose they were bound in
		if ( !::skeleton.empty() && !::joints.count( &entity ) ) {
			pod::AABB around = { ::placeOf( *::skeleton.front().joint ), ::placeOf( *::skeleton.front().joint ) };
			for ( auto& bone : ::skeleton ) { const auto p = ::placeOf( *bone.joint ); around.min = uf::vector::min( around.min, p ); around.max = uf::vector::max( around.max, p ); }
			const float pad = uf::vector::norm( around.max - around.min ) * 0.15f; // (the top joint is the neck, the head is past it)
			::box( { around.min - pod::Vector3f{ pad, pad, pad }, around.max + pod::Vector3f{ pad, pad, pad } }, colour );
			return;
		}
		pod::Graph* graph = NULL;
		if ( auto* node = uf::graph::nodeOf( entity, &graph ); node && graph && ::meshBox( *graph, *node, colour ) ) return;
		if ( entity.hasComponent<pod::Graph>() ) {
			auto& own = entity.getComponent<pod::Graph>();
			bool any = false;
			for ( auto& node : own.nodes ) any = ::meshBox( own, node, colour ) || any;
			if ( any ) return;
		}
		if ( entity.hasComponent<pod::Transform<>>() ) ::cross( uf::transform::flatten( entity.getComponent<pod::Transform<>>() ).position, 10.0f, colour );
	}
	// the joints of what is selected (as the physics draws them) and the bodies at their other ends
	void constraintsOf( uf::Object& entity ) {
		if ( !entity.hasComponent<pod::PhysicsBody>() ) return;
		const auto& body = entity.getComponent<pod::PhysicsBody>();
		if ( !body.world ) return;
		for ( const auto* constraint : body.world->constraints ) {
			if ( constraint->a != &body && constraint->b != &body ) continue;
			impl::drawConstraint( *constraint, true );
			const auto* other = constraint->a == &body ? constraint->b : constraint->a;
			if ( other ) ::shape( *other, { 1.0f, 0.55f, 0.1f, 0.4f } );
		}
	}

	// how what is selected is shown (`engine.editor.selection`): its shape (`volume`), a line round its pixels (the renderer's `outline` post pass), or both
	enum class Look : uint8_t { SHAPE, OUTLINE, BOTH } look = Look::OUTLINE;
	const char* nameOf( Look look ) { return look == Look::SHAPE ? "shape" : look == Look::OUTLINE ? "outline" : "both"; }
	bool lookOf( const uf::stl::string& name ) {
		for ( auto l : { Look::SHAPE, Look::OUTLINE, Look::BOTH } ) if ( name == ::nameOf( l ) ) { ::look = l; return true; }
		return false;
	}
	// the objects that draw an entity and what is under it (the graph's: an instance's object), as many as the pass takes
	void objectsOf( uf::Object& entity, uf::stl::vector<uint32_t>& objects, size_t depth = 0 ) {
		const auto add = [&]( const pod::Node& node ) {
			if ( node.mesh < 0 || node.object < 0 || objects.size() >= 64 ) return;
			if ( std::find( objects.begin(), objects.end(), (uint32_t) node.object ) == objects.end() ) objects.emplace_back( node.object );
		};
		if ( const auto* node = uf::graph::nodeOf( entity ) ) add( *node );
		else if ( entity.hasComponent<pod::Graph>() ) for ( const auto& node : entity.getComponent<pod::Graph>().nodes ) add( node );
		if ( depth < 8 ) for ( auto* child : entity.getChildren() ) ::objectsOf( *(uf::Object*) child, objects, depth + 1 );
	}
	size_t outlined = 0;
	// the line round what is selected, if it is drawn with objects and the renderer has the pass; how many objects it is round
	size_t outline( uf::Object* chosen ) {
	#if UF_USE_VULKAN
		if ( !uf::renderer::hasRenderMode( "", true ) || uf::renderer::getRenderMode( "", true ).getType() != "Deferred" ) return 0;
		auto& mode = (uf::renderer::DeferredRenderMode&) uf::renderer::getRenderMode( "", true );
		const auto* post = mode.post( "outline" );
		if ( !post || !post->usable ) return 0;
		uf::stl::vector<uint32_t> objects;
		if ( chosen && ::look != Look::SHAPE ) ::objectsOf( *chosen, objects );
		if ( !objects.empty() ) {
			ext::json::Value selected, count, scale, exposure, gamma;
			for ( auto object : objects ) selected.emplace_back( object );
			count = (uint64_t) objects.size();
			scale = uf::gui::scale();
			// (it is drawn before the tonemap and the gamma: its colour is undone through them)
			auto& light = uf::scene::getCurrentScene().getComponent<uf::Serializer>()["light"];
			exposure = light["exposure"].as<float>( 1.0f );
			gamma = light["gamma"].as<float>( 1.0f );
			mode.postSet( "outline", "selected", selected );
			mode.postSet( "outline", "count", count );
			mode.postSet( "outline", "scale", scale );
			mode.postSet( "outline", "exposure", exposure );
			mode.postSet( "outline", "gamma", gamma );
		}
		mode.postEnable( "outline", !objects.empty() );
		return objects.size();
	#else
		return 0;
	#endif
	}

	// the bodiless things' marks, and what is selected: its shape (a body's, its meshes' boxes, a bigger mark) unless a line is round it
	void marks() {
		const pod::Vector4f orange = { 1.0f, 0.55f, 0.1f, 1 };
		auto* chosen = ::selection();
		::bodiless( [&]( uf::Object& object, const pod::Vector3f& position ) {
			if ( &object != chosen ) ::cross( position, 5.0f, { 0.6f, 0.6f, 0.65f, 1 } );
		});
		::outlined = ::outline( chosen );
		if ( !chosen ) return;
		if ( ::look != Look::OUTLINE || ::outlined == 0 ) ::volume( *chosen, orange );
		::constraintsOf( *chosen );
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
	void moved( uf::Object& entity, const pod::Transform<>& before ) {
		const auto& now = entity.getComponent<pod::Transform<>>();
		if ( now.position == before.position && now.orientation == before.orientation && now.scale == before.scale ) return;
		const bool first = !::edits.count( entity.getUid() );
		auto& made = ::edited( entity );
		if ( first ) made.transform = before;
		made.moved = true;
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
		uf::graph::letGo( entity ); // (a bone that was put somewhere goes back to its animation)
		::edits.erase( it );
	}

	// the history (Ctrl+Z, Ctrl+Y): a change is an entity as it was before and after one thing done to it (a drag of a handle, a field from its first edit until none is being edited, a console set, a revert)
	struct State {
		pod::Transform<> transform;
		ext::json::Value metadata;
		bool held = false; // a bone held where it was put
	};
	struct Change {
		size_t uid = 0;
		State before, after;
		bool moved = false;
		uf::stl::vector<uf::stl::vector<uf::stl::string>> paths; // (what a save would write, should it be done again)
	};
	uf::stl::vector<Change> undos, redos;
	Change pending;
	bool open = false;
	State stateOf( uf::Object& entity ) {
		State state;
		if ( entity.hasComponent<pod::Transform<>>() ) state.transform = entity.getComponent<pod::Transform<>>();
		if ( entity.hasComponent<uf::Serializer>() ) state.metadata = entity.getComponent<uf::Serializer>();
		const auto* node = uf::graph::nodeOf( entity );
		state.held = node && node->holding;
		return state;
	}
	bool same( const State& a, const State& b ) {
		return a.transform.position == b.transform.position && a.transform.orientation == b.transform.orientation && a.transform.scale == b.transform.scale && a.metadata == b.metadata && a.held == b.held;
	}
	void restore( uf::Object& entity, const State& state ) {
		if ( entity.hasComponent<pod::Transform<>>() ) {
			auto& transform = entity.getComponent<pod::Transform<>>();
			transform.position = state.transform.position; transform.orientation = state.transform.orientation; transform.scale = state.transform.scale;
		}
		if ( entity.hasComponent<uf::Serializer>() ) {
			(ext::json::Value&) entity.getComponent<uf::Serializer>() = state.metadata;
			entity.callHook( "object:Deserialize.%UID%" );
		}
		if ( !state.held ) uf::graph::letGo( entity );
	}
	void commit() {
		if ( !::open ) return;
		::open = false;
		auto* entity = (uf::Object*) uf::scene::getCurrentScene().findByUid( ::pending.uid );
		if ( !entity ) return;
		::pending.after = ::stateOf( *entity );
		if ( ::same( ::pending.before, ::pending.after ) ) return;
		::undos.emplace_back( std::move( ::pending ) );
		if ( ::undos.size() > 256 ) ::undos.erase( ::undos.begin() );
		::redos.clear();
	}
	// what the entity is (or was, given) as something is begun to be done to it
	void begin( uf::Object& entity, const State* was ) {
		if ( ::open && ::pending.uid == entity.getUid() ) return;
		::commit();
		::pending = {};
		::pending.uid = entity.getUid();
		::pending.before = was ? *was : ::stateOf( entity );
		::open = true;
	}
	void touched( bool moved, const uf::stl::vector<uf::stl::string>* path ) {
		::pending.moved = ::pending.moved || moved;
		if ( path && std::find( ::pending.paths.begin(), ::pending.paths.end(), *path ) == ::pending.paths.end() ) ::pending.paths.emplace_back( *path );
	}
	// back a change, or on again; what is changed then is unsaved, unless it is back to what was loaded
	void step( bool back ) {
		::commit();
		auto& from = back ? ::undos : ::redos;
		auto& to = back ? ::redos : ::undos;
		if ( from.empty() ) return;
		auto change = std::move( from.back() );
		from.pop_back();
		auto* entity = (uf::Object*) uf::scene::getCurrentScene().findByUid( change.uid );
		if ( !entity ) return; // (gone)
		auto& made = ::edited( *entity );
		made.moved = made.moved || change.moved;
		for ( const auto& path : change.paths ) if ( std::find( made.paths.begin(), made.paths.end(), path ) == made.paths.end() ) made.paths.emplace_back( path );
		::restore( *entity, back ? change.before : change.after );
		const auto now = ::stateOf( *entity );
		if ( now.transform.position == made.transform.position && now.transform.orientation == made.transform.orientation && now.transform.scale == made.transform.scale && now.metadata == made.metadata && !now.held ) ::edits.erase( entity->getUid() );
		to.emplace_back( std::move( change ) );
	}
	// a revert is a change too
	void reverted( uf::Object& entity ) {
		auto it = ::edits.find( entity.getUid() );
		if ( it == ::edits.end() ) return;
		::begin( entity );
		::pending.moved = it->second.moved;
		::pending.paths = it->second.paths;
		::revert( entity );
		::commit();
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
	bool assign( uf::Object& entity, const uf::stl::vector<uf::stl::string>& path, const ext::json::Value& value );
	bool set( uf::Object& entity, const uf::stl::vector<uf::stl::string>& path, const ext::json::Value& value ) {
		::begin( entity );
		const bool done = ::assign( entity, path, value );
		if ( done ) { const uf::stl::vector<uf::stl::string> where( path.begin() + 1, path.end() ); ::touched( path[0] == "transform", path[0] == "metadata" ? &where : NULL ); }
		::commit();
		return done;
	}
	bool assign( uf::Object& entity, const uf::stl::vector<uf::stl::string>& path, const ext::json::Value& value ) {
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
				// its name in sight across, when it is clicked or picked in the world
				auto across = [](){ ImGui::SetScrollX( std::max( 0.0f, ImGui::GetScrollX() + ImGui::GetItemRectMin().x - ImGui::GetWindowPos().x - 24.0f * uf::gui::scale() ) ); };
				if ( ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen() ) { ::choose( &entity ); across(); }
				if ( &entity == chosen && revealed != entity.getUid() ) { ImGui::SetScrollHereY(); across(); revealed = entity.getUid(); }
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
	void members( ext::json::Value& value, uf::stl::vector<uf::stl::string>& path, const std::function<void( const uf::stl::vector<uf::stl::string>&, const ext::json::Value& )>& changed ) {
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
			else { const ext::json::Value old = member; if ( ::field( key, member ) ) changed( path, old ); }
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
		if ( ImGui::Button( "Revert" ) ) ::reverted( entity );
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
				if ( !::open || ::pending.uid != entity.getUid() ) { auto was = ::stateOf( entity ); was.transform = before; ::begin( entity, &was ); }
				::touched( true, NULL );
				const bool first = !::edits.count( entity.getUid() );
				auto& made = ::edited( entity );
				if ( first ) made.transform = before;
				made.moved = true;
			}
		}
		if ( entity.hasComponent<uf::Serializer>() && ImGui::CollapsingHeader( "Metadata", ImGuiTreeNodeFlags_DefaultOpen ) ) {
			auto& metadata = (ext::json::Value&) entity.getComponent<uf::Serializer>();
			uf::stl::vector<uf::stl::string> path;
			::members( metadata, path, [&]( const uf::stl::vector<uf::stl::string>& where, const ext::json::Value& old ) {
				const bool first = !::edits.count( entity.getUid() );
				const bool starting = !::open || ::pending.uid != entity.getUid();
				if ( first || starting ) {
					// as it was: as it is, with the old value put back where the widget changed it
					auto was = ::stateOf( entity );
					ext::json::Value* at = &was.metadata;
					for ( const auto& key : where ) at = ext::json::isArray( *at ) ? &(*at)[std::strtoul( key.c_str(), NULL, 10 )] : &(*at)[key];
					*at = old;
					if ( starting ) ::begin( entity, &was );
					if ( first ) ::edited( entity ).metadata = was.metadata;
				}
				::touched( false, &where );
				auto& made = ::edited( entity );
				if ( std::find( made.paths.begin(), made.paths.end(), where ) == made.paths.end() ) made.paths.emplace_back( where );
				entity.callHook( "object:Deserialize.%UID%" );
			});
		}
		// a field let go is the end of what was done
		if ( ::open && !ImGui::IsAnyItemActive() && ::gizmo.active == uf::gizmo::NONE ) ::commit();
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
		ImGui::SameLine( 0, 24 );
		ImGui::BeginDisabled( ::undos.empty() && !::open );
		if ( ImGui::Button( "Undo" ) ) ::step( true );
		ImGui::EndDisabled();
		ImGui::SameLine();
		ImGui::BeginDisabled( ::redos.empty() );
		if ( ImGui::Button( "Redo" ) ) ::step( false );
		ImGui::EndDisabled();
		// the handles: what they do (W, E, R) and on whose axes
		ImGui::SameLine( 0, 24 );
		const std::pair<const char*, uf::gizmo::Mode> modes[] = { { "Move", uf::gizmo::Mode::MOVE }, { "Rotate", uf::gizmo::Mode::TURN }, { "Scale", uf::gizmo::Mode::SIZE } };
		for ( const auto& [ name, mode ] : modes ) {
			const bool on = ::gizmo.mode == mode;
			if ( on ) ImGui::PushStyleColor( ImGuiCol_Button, ImGui::GetStyle().Colors[ImGuiCol_ButtonActive] );
			if ( ImGui::Button( name ) ) ::gizmo.mode = mode;
			if ( on ) ImGui::PopStyleColor();
			ImGui::SameLine();
		}
		if ( ImGui::Button( ::gizmo.space == uf::gizmo::Space::WORLD ? "World" : "Local" ) ) ::gizmo.space = ::gizmo.space == uf::gizmo::Space::WORLD ? uf::gizmo::Space::LOCAL : uf::gizmo::Space::WORLD;
		ImGui::SameLine( 0, 24 );
		if ( ImGui::Button( FMT_FORMAT( "Selection: {}###look", ::nameOf( ::look ) ).c_str() ) ) ::look = ::look == Look::SHAPE ? Look::OUTLINE : ::look == Look::OUTLINE ? Look::BOTH : Look::SHAPE;
		if ( ImGui::IsItemHovered() ) ImGui::SetTooltip( "How what is selected is shown: its shape, a line round it, or both" );
		const char* hint = "F1 leaves";
		ImGui::SameLine( ImGui::GetWindowWidth() - ImGui::CalcTextSize( hint ).x - ImGui::GetStyle().WindowPadding.x );
		ImGui::TextDisabled( "%s", hint );
		::BAR = ImGui::GetWindowHeight();
		ImGui::End();
	}

	uf::stl::string status() {
		const auto eye = uf::editor::transformOf( ::orbit ).position;
		auto* chosen = ::selection();
		return FMT_FORMAT( "editing={} paused={} steps={} sim={:.3f} eye={:.2f},{:.2f},{:.2f} pivot={:.2f},{:.2f},{:.2f} yaw={:.1f} pitch={:.1f} distance={:.2f} unsaved={} undo={} redo={} gizmo={}{} hovered={} held={} look={} outlined={} selected={}:{}", uf::editor::editing(), uf::physics::time::paused, uf::physics::time::steps, uf::physics::time::current,
			eye.x, eye.y, eye.z, ::orbit.pivot.x, ::orbit.pivot.y, ::orbit.pivot.z, ::orbit.yaw * 180.0f / PI, ::orbit.pitch * 180.0f / PI, ::orbit.distance, ::edits.size(), ::undos.size(), ::redos.size(), ::gizmo.mode == uf::gizmo::Mode::MOVE ? "move" : ::gizmo.mode == uf::gizmo::Mode::TURN ? "rotate" : "scale", ::gizmo.space == uf::gizmo::Space::WORLD ? "" : ",local", ::gizmo.hovered, chosen && uf::graph::nodeOf( *chosen ) && uf::graph::nodeOf( *chosen )->holding, ::nameOf( ::look ), ::outlined, chosen ? chosen->getUid() : 0, chosen ? chosen->getName() : uf::stl::string( "" ) );
	}
}

bool uf::editor::editing() { return ::looking.load() != NULL; }
uf::Object* uf::editor::camera() { return ::looking.load(); }

void uf::editor::open( bool on ) {
	if ( on == editing() ) return;
	if ( !on ) {
		::looking = NULL;
		::outlined = ::outline( NULL );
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
	::lookOf( uf::config["engine"]["editor"]["selection"].as<uf::stl::string>( ::nameOf( ::look ) ) );
	uf::hooks.addHook( "gui:IMGUI.tick", [](){
		if ( !uf::editor::editing() || uf::scene::scenes.empty() ) return;
		::bar();
		::tree();
		::inspector();
	});
	uf::console::registerCommand( "editor", "The scene editor (F1 when engine.editor.enabled): editor [on|off|toggle] | play | pause | step [n] | view front|back|left|right|top|bottom | orbit <yaw> <pitch> (degrees) | zoom <factor> | select <uid> | pick <x> <y> (window pixels) | project <uid> (where it is in the window) | frame (the selection) | pivot <x> <y> <z> | get <path> | set <path> <json> (the selection's: transform/position, metadata/light/power, ...) | revert | save (what was changed, into the files) | undo | redo (Ctrl+Z, Ctrl+Y) | gizmo move|rotate|scale|world|local (the handles: W, E, R) | selection shape|outline|both (how what is selected is shown)", []( const uf::stl::vector<uf::stl::string>& arguments ) -> uf::stl::string {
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
		// where the selection's handles are in the window (to drag them): an arm's point at 0.6 of it and its tip, a ring's points at 45 and 90 degrees
		else if ( verb == "handles" ) {
			auto* chosen = ::selection();
			if ( !chosen || !chosen->hasComponent<pod::Transform<>>() ) return "error: nothing to handle";
			const auto view = ::view();
			const auto world = ::worldOf( *chosen );
			const float arm = ::gizmo.length * view.pixel( world.position );
			const bool own = ::gizmo.mode == uf::gizmo::Mode::SIZE || ::gizmo.space == uf::gizmo::Space::LOCAL;
			auto axis = [&]( int i ) { const pod::Vector3f e[3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } }; return own ? uf::quaternion::rotate( world.orientation, e[i] ) : e[i]; };
			uf::stl::string out;
			const char* names[3] = { "x", "y", "z" };
			for ( int i = 0; i < 3; ++i ) {
				pod::Vector3f a, b;
				if ( ::gizmo.mode == uf::gizmo::Mode::TURN ) {
					const auto u = axis( ( i + 1 ) % 3 ), v = axis( ( i + 2 ) % 3 );
					a = world.position + ( u + v ) * ( arm * 0.70710678f ); b = world.position + v * arm;
				} else { a = world.position + axis( i ) * ( arm * 0.6f ); b = world.position + axis( i ) * arm; }
				const auto pa = view.project( a ), pb = view.project( b );
				out += FMT_FORMAT( "{}{} {} {} {} {}", out.empty() ? "" : " ", names[i], (int) pa.x, (int) pa.y, (int) pb.x, (int) pb.y );
			}
			return out;
		}
		else if ( verb == "gizmo" && arguments.size() >= 2 ) {
			const auto& what = arguments[1];
			if ( what == "move" ) ::gizmo.mode = uf::gizmo::Mode::MOVE;
			else if ( what == "rotate" ) ::gizmo.mode = uf::gizmo::Mode::TURN;
			else if ( what == "scale" ) ::gizmo.mode = uf::gizmo::Mode::SIZE;
			else if ( what == "world" || what == "local" ) ::gizmo.space = what == "world" ? uf::gizmo::Space::WORLD : uf::gizmo::Space::LOCAL;
			else return "invalid invocation: editor gizmo move|rotate|scale|world|local";
		}
		else if ( verb == "selection" ) { if ( arguments.size() < 2 || !::lookOf( arguments[1] ) ) return "invalid invocation: editor selection shape|outline|both"; }
		else if ( verb == "save" ) return ( ::saveStatus = ::save() );
		else if ( verb == "undo" || verb == "redo" ) ::step( verb == "undo" );
		else if ( verb == "get" || verb == "set" || verb == "revert" ) {
			auto* chosen = ::selection();
			if ( !chosen ) return "error: nothing selected";
			if ( verb == "revert" ) { ::reverted( *chosen ); return "reverted"; }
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
			if ( entity->hasComponent<pod::PhysicsBody>() ) { const auto bounds = impl::computeAABB( entity->getComponent<pod::PhysicsBody>() ); position = ( bounds.min + bounds.max ) * 0.5f; }
			auto& camera = ::entity->getComponent<uf::Camera>();
			const auto clip = uf::matrix::multiply( uf::matrix::multiply( camera.getProjection(), camera.getView() ), pod::Vector4f{ position.x, position.y, position.z, 1.0f }, true );
			const auto size = ::viewport();
			return FMT_FORMAT( "at {} {} ndc {:.3f} {:.3f} depth {:.4f}", (int) ( ( clip.x + 1.0f ) * 0.5f * size.x ), (int) ( ( clip.y + 1.0f ) * 0.5f * size.y ), clip.x, clip.y, clip.z );
		}
		else if ( !verb.empty() ) return "invalid invocation: editor [on|off|toggle] | play | pause | step [n] | view <side> | orbit <yaw> <pitch> | zoom <factor> | select <uid> | pick <x> <y> | project <uid> | frame | pivot <x> <y> <z> | get <path> | set <path> <json> | revert | save | undo | redo | gizmo move|rotate|scale|world|local | selection shape|outline|both";
		if ( uf::editor::editing() ) ::place();
		return ::status();
	});
}
void uf::editor::tick() {
	if ( ::pressed( uf::inputs::kbm::states::F1 ) && uf::editor::enabled ) uf::editor::open( !uf::editor::editing() );
	if ( !uf::editor::editing() ) return;
	if ( uf::scene::scenes.empty() ) return;
	::findJoints();
	::findSkeleton();
	::control();
	::place();
	::grid();
	::marks();
	::drawSkeleton();
	// the handles over the selection, in the Gui's pixels
	if ( auto* chosen = ::selection(); chosen && chosen->hasComponent<pod::Transform<>>() ) {
		const auto size = ::viewport();
		uf::gizmo::draw( ::gizmo, ::view(), ::worldOf( *chosen ), (float) uf::renderer::settings::width / size.x / uf::gui::scale() );
	}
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
