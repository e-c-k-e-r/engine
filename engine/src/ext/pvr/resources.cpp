#if UF_USE_PVR

#include "backend.h"
#include <uf/utils/renderer/enums.h>
#include <cstring>

ext::pvr::State& ext::pvr::state() {
	static State s;
	return s;
}

// textures: the PVR's own layouts as they are (a .dtex's), anything else made 16-bit and twiddled at a power of two from 8 to 1024
namespace {
	using namespace ext::pvr;
	namespace Format = uf::renderer::enums::Format;

	uint32_t power( uint32_t n ) { uint32_t p = 8; while ( p < n && p < 1024 ) p <<= 1; return p; }

	void release( State& s, Texture& t ) {
		if ( t.memory != vram::NONE ) s.retired.push_back( { t.memory } );
		t.memory = vram::NONE;
		t.layout = {};
	}
	void upload( Texture& t, const uf::Image& source ) {
		if ( t.desc.kind != uf::renderer::TextureKind::FLAT ) return; // (cubes, volumes, arrays: nothing the PVR draws yet)
		const auto size = source.getDimensions();
		if ( size.x == 0 || size.y == 0 ) return;

		if ( source.format >= Format::PVR_ARGB1555_TWID && source.format <= Format::PVR_ARGB4444_VQ_MIPMAP ) {
			const uint32_t f = (uint32_t) source.format - Format::PVR_ARGB1555_TWID;
			t.layout.pixel = (Pixel) ( f % 3 ); // (each kind in the order 1555, 565, 4444)
			t.layout.twiddled = true; // (a VQ texture's indices are twiddled whatever its file says)
			t.layout.vq = source.format >= Format::PVR_ARGB1555_VQ_TWID;
			t.layout.mipmap = ( source.format >= Format::PVR_ARGB1555_VQ_MIPMAP_TWID && source.format <= Format::PVR_ARGB4444_VQ_MIPMAP_TWID ) || source.format >= Format::PVR_ARGB1555_VQ_MIPMAP;
			t.layout.width = (uint16_t) size.x; t.layout.height = (uint16_t) size.y;
			const auto& pixels = source.getPixels();
			t.memory = vram::allocate( pixels.size() );
			if ( t.memory == vram::NONE ) { UF_MSG_ERROR( "pvr: no video memory for a {}x{} texture", size.x, size.y ); return; }
			vram::write( t.memory, pixels.data(), pixels.size() & ~(size_t) 1 );
			t.layout.address = t.memory;
			return;
		}

		// 8-bit RGBA (or RGB); a lightmap's RGBE as colour (the PVR does not decode it as it draws)
		const uf::Image* image = &source;
		uf::Image decoded;
		if ( t.desc.rgbe ) { decoded = source; uf::image::decodeRGBE( decoded ); image = &decoded; }
		const size_t channels = image->getChannels();
		if ( image->getBpp() != 8 * channels || ( channels != 3 && channels != 4 ) ) { UF_MSG_WARNING( "pvr: a texture of {} bits a pixel is not drawn", image->getBpp() ); return; }
		const auto* in = image->getPixels().data();

		const uint32_t w = ::power( size.x ), h = ::power( size.y );
		static thread_local uf::stl::vector<uint8_t> rgba;
		rgba.resize( (size_t) w * h * 4 );
		bool opaque = true;
		for ( uint32_t y = 0; y < h; ++y ) for ( uint32_t x = 0; x < w; ++x ) {
			const uint8_t* p = in + ( (size_t) ( y * size.y / h ) * size.x + ( x * size.x / w ) ) * channels; // (nearest, to the power of two)
			uint8_t* q = &rgba[( (size_t) y * w + x ) * 4];
			if ( t.desc.usage == uf::renderer::TextureUsage::COVERAGE ) { q[0] = q[1] = q[2] = 255; q[3] = channels == 4 ? p[3] : p[0]; }
			else { q[0] = p[0]; q[1] = p[1]; q[2] = p[2]; q[3] = channels == 4 ? p[3] : 255; }
			opaque = opaque && q[3] == 255;
		}
		t.layout.pixel = opaque ? Pixel::RGB565 : Pixel::ARGB4444;
		t.layout.twiddled = true;
		t.layout.width = (uint16_t) w; t.layout.height = (uint16_t) h;
		static thread_local uf::stl::vector<uint16_t> texels;
		texels.resize( (size_t) w * h );
		ext::pvr::convert( rgba.data(), w, h, t.layout.pixel, true, texels.data() );
		t.memory = vram::allocate( texels.size() * 2 );
		if ( t.memory == vram::NONE ) { UF_MSG_ERROR( "pvr: no video memory for a {}x{} texture", w, h ); return; }
		vram::write( t.memory, texels.data(), texels.size() * 2 );
		t.layout.address = t.memory;
	}
}

uf::renderer::TextureId ext::pvr::createTexture( const uf::Image& image, const uf::renderer::TextureDesc& desc ) {
	auto& s = state();
	std::lock_guard<std::mutex> lock( s.mutex );
	Texture t;
	t.desc = desc;
	::upload( t, image );
	return s.textures.add( t );
}
void ext::pvr::updateTexture( uf::renderer::TextureId id, const uf::Image& image ) {
	auto& s = state();
	std::lock_guard<std::mutex> lock( s.mutex );
	auto* t = s.textures.get( id );
	if ( !t ) return;
	::release( s, *t );
	::upload( *t, image );
}
void ext::pvr::destroyTexture( uf::renderer::TextureId id ) {
	auto& s = state();
	std::lock_guard<std::mutex> lock( s.mutex );
	auto* t = s.textures.get( id );
	if ( !t ) return;
	::release( s, *t );
	s.textures.remove( id );
}
// video memory let go of a while ago (the frames the PVR may still draw done with it); at the end, all of it
void ext::pvr::tickRetired( bool all ) {
	auto& s = state();
	for ( size_t i = 0; i < s.retired.size(); ) {
		auto& r = s.retired[i];
		if ( !all && r.ticks-- > 0 ) { ++i; continue; }
		vram::release( r.memory );
		r = s.retired.back(); s.retired.pop_back();
	}
}
void ext::pvr::releaseAll() {
	auto& s = state();
	s.textures.each( [&]( uint32_t, Texture& t ) { ::release( s, t ); } );
	ext::pvr::tickRetired( true );
	s.textures.clear(); s.scenes.clear(); s.meshes.clear(); s.drawables.clear(); s.views.clear();
	s.frame.clear();
	s.image = {};
}

// views: a camera and what it draws
uf::renderer::ViewId ext::pvr::createView( const uf::renderer::ViewDesc& ) {
	auto& s = state();
	std::lock_guard<std::mutex> lock( s.mutex );
	return s.views.add( View{} );
}
void ext::pvr::destroyView( uf::renderer::ViewId id ) {
	auto& s = state();
	std::lock_guard<std::mutex> lock( s.mutex );
	s.views.remove( id );
}
void ext::pvr::setCamera( uf::renderer::ViewId id, const uf::renderer::Camera& camera ) {
	auto& s = state();
	std::lock_guard<std::mutex> lock( s.mutex );
	if ( auto* v = s.views.get( id ) ) v->camera = camera;
}
void ext::pvr::setSettings( uf::renderer::ViewId id, const uf::renderer::ViewSettings& settings ) {
	auto& s = state();
	std::lock_guard<std::mutex> lock( s.mutex );
	if ( auto* v = s.views.get( id ) ) v->settings = settings;
}
void ext::pvr::setScene( uf::renderer::ViewId id, uf::renderer::SceneId scene ) {
	auto& s = state();
	std::lock_guard<std::mutex> lock( s.mutex );
	if ( auto* v = s.views.get( id ) ) v->scene = scene;
}

// scenes: copies of the arrays the frame reads (the rest, the GI's and the like, are not kept)
uf::renderer::SceneId ext::pvr::createScene() {
	auto& s = state();
	std::lock_guard<std::mutex> lock( s.mutex );
	return s.scenes.add( Scene{} );
}
void ext::pvr::destroyScene( uf::renderer::SceneId id ) {
	auto& s = state();
	std::lock_guard<std::mutex> lock( s.mutex );
	s.scenes.remove( id );
}
bool ext::pvr::uploadArray( uf::renderer::SceneId id, uf::renderer::SceneArray array, const void* data, size_t bytes, const uf::stl::vector<uf::renderer::ByteRange>& changed ) {
	using A = uf::renderer::SceneArray;
	if ( array != A::INSTANCES && array != A::OBJECTS && array != A::MATERIALS && array != A::TEXTURES && array != A::JOINTS ) return false;
	auto& s = state();
	std::lock_guard<std::mutex> lock( s.mutex );
	auto* scene = s.scenes.get( id );
	if ( !scene || !data ) return false;
	auto& copy = scene->arrays[(size_t) array];
	const bool whole = changed.empty() || copy.size() != bytes;
	copy.resize( bytes );
	if ( whole ) { memcpy( copy.data(), data, bytes ); return false; }
	for ( auto& range : changed ) {
		if ( range.offset >= bytes ) continue;
		memcpy( copy.data() + range.offset, (const uint8_t*) data + range.offset, std::min( range.length, bytes - range.offset ) );
	}
	return false; // (nothing is bound to it that would need binding again)
}
void ext::pvr::setImages( uf::renderer::SceneId id, const uf::stl::vector<uf::renderer::TextureId>& flat, const uf::stl::vector<uf::renderer::TextureId>& cubes, int32_t ) {
	auto& s = state();
	std::lock_guard<std::mutex> lock( s.mutex );
	auto* scene = s.scenes.get( id );
	if ( !scene ) return;
	scene->flat = flat;
	scene->cubes = cubes;
}

// meshes (the engine's, by reference) and what draws them
uf::renderer::MeshId ext::pvr::registerMesh( const uf::Mesh& mesh ) {
	auto& s = state();
	std::lock_guard<std::mutex> lock( s.mutex );
	return s.meshes.add( Mesh{ &mesh } );
}
bool ext::pvr::updateMesh( uf::renderer::MeshId id, const uf::Mesh& mesh ) {
	auto& s = state();
	std::lock_guard<std::mutex> lock( s.mutex );
	if ( auto* m = s.meshes.get( id ) ) m->mesh = &mesh;
	return false; // (each frame reads it as it is: nothing recorded)
}
void ext::pvr::destroyMesh( uf::renderer::MeshId id ) {
	auto& s = state();
	std::lock_guard<std::mutex> lock( s.mutex );
	s.meshes.remove( id );
}
uf::renderer::DrawableId ext::pvr::addDrawable( uf::renderer::SceneId scene, uf::renderer::MeshId mesh, const uf::renderer::DrawState& drawState, uf::stl::vector<pod::Primitive>* ) {
	auto& s = state();
	std::lock_guard<std::mutex> lock( s.mutex );
	if ( !s.meshes.get( mesh ) ) return 0;
	Drawable d;
	d.scene = scene; d.mesh = mesh; d.state = drawState;
	return s.drawables.add( d );
}
void ext::pvr::removeDrawable( uf::renderer::DrawableId id ) {
	auto& s = state();
	std::lock_guard<std::mutex> lock( s.mutex );
	s.drawables.remove( id );
}
void ext::pvr::setVisible( uf::renderer::DrawableId id, bool visible ) {
	auto& s = state();
	std::lock_guard<std::mutex> lock( s.mutex );
	if ( auto* d = s.drawables.get( id ) ) d->visible = visible;
}

#endif
