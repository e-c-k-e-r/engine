#if UF_USE_PVR

#include <uf/ext/pvr/formats.h>
#include <uf/ext/pvr/vram.h>
#include <uf/utils/tests/tests.h>
#include <uf/utils/memory/vector.h>
#include <cstring>

#if UF_USE_DC_TEXCONV
#include <texconv/twiddler.h>
#endif

// a header's fields come back as they were put in, through the hardware's words
TEST(PVR_HeaderFieldsRoundTrip, {
	ext::pvr::HeaderDesc desc;
	desc.list = ext::pvr::List::PUNCH_THROUGH;
	desc.stripLength = 3; desc.clip = 2;
	desc.gouraud = false; desc.offset = true; desc.modifier = true;
	desc.depth = ext::pvr::Depth::LEQUAL; desc.depthWrite = false; desc.cull = ext::pvr::Cull::CW;
	desc.source = ext::pvr::Blend::SOURCE_ALPHA; desc.destination = ext::pvr::Blend::INVERSE_SOURCE_ALPHA;
	desc.destinationAccumulator = true;
	desc.fog = ext::pvr::Fog::TABLE2; desc.colorClamp = true; desc.alpha = true;
	auto& t = desc.texture;
	t.enabled = true;
	t.layout = { 0x123460, 256, 32, ext::pvr::Pixel::ARGB4444, true, true, true, false };
	t.shading = ext::pvr::Shading::DECAL; t.filter = ext::pvr::Filter::TRILINEAR2;
	t.ignoreAlpha = true; t.clampU = true; t.flipV = true; t.mipBias = 9; t.supersample = true;

	const auto back = ext::pvr::describe( ext::pvr::compile( desc ) );
	EXPECT_EQ( (int) back.list, (int) desc.list );
	EXPECT_EQ( back.stripLength, desc.stripLength ); EXPECT_EQ( back.clip, desc.clip );
	EXPECT_EQ( back.gouraud, desc.gouraud ); EXPECT_EQ( back.offset, desc.offset ); EXPECT_EQ( back.modifier, desc.modifier );
	EXPECT_EQ( (int) back.depth, (int) desc.depth ); EXPECT_EQ( back.depthWrite, desc.depthWrite ); EXPECT_EQ( (int) back.cull, (int) desc.cull );
	EXPECT_EQ( (int) back.source, (int) desc.source ); EXPECT_EQ( (int) back.destination, (int) desc.destination );
	EXPECT_EQ( back.sourceAccumulator, desc.sourceAccumulator ); EXPECT_EQ( back.destinationAccumulator, desc.destinationAccumulator );
	EXPECT_EQ( (int) back.fog, (int) desc.fog ); EXPECT_EQ( back.colorClamp, desc.colorClamp ); EXPECT_EQ( back.alpha, desc.alpha );
	const auto& u = back.texture;
	EXPECT_TRUE( u.enabled );
	EXPECT_EQ( u.layout.address, t.layout.address ); EXPECT_EQ( u.layout.width, t.layout.width ); EXPECT_EQ( u.layout.height, t.layout.height );
	EXPECT_EQ( (int) u.layout.pixel, (int) t.layout.pixel );
	EXPECT_EQ( u.layout.twiddled, t.layout.twiddled ); EXPECT_EQ( u.layout.vq, t.layout.vq ); EXPECT_EQ( u.layout.mipmap, t.layout.mipmap ); EXPECT_EQ( u.layout.stride, t.layout.stride );
	EXPECT_EQ( (int) u.shading, (int) t.shading ); EXPECT_EQ( (int) u.filter, (int) t.filter );
	EXPECT_EQ( u.ignoreAlpha, t.ignoreAlpha ); EXPECT_EQ( u.clampU, t.clampU ); EXPECT_EQ( u.clampV, t.clampV ); EXPECT_EQ( u.flipU, t.flipU ); EXPECT_EQ( u.flipV, t.flipV );
	EXPECT_EQ( u.mipBias, t.mipBias ); EXPECT_EQ( u.supersample, t.supersample );
})

// the words of KallistiOS's default coloured opaque polygon (pvr_poly_cxt_col: gouraud, culling CCW, depth GEQUAL, blend one/zero, no fog)
TEST(PVR_HeaderWordsAreTheHardwares, {
	ext::pvr::HeaderDesc desc;
	desc.cull = ext::pvr::Cull::CCW;
	auto h = ext::pvr::compile( desc );
	EXPECT_EQ( h.cmd, 0x80840002u ); // polygon, group, strip length 2, opaque, gouraud
	EXPECT_EQ( h.mode1, 0xD0000000u ); // GEQUAL, CCW, depth written
	EXPECT_EQ( h.mode2, 0x20800000u ); // one, zero, fog off
	EXPECT_EQ( h.mode3, 0u );

	// textured: a 64 x 32 RGB565 twiddled texture at 0x8000, bilinear, modulated
	desc.texture.enabled = true;
	desc.texture.layout = { 0x8000, 64, 32, ext::pvr::Pixel::RGB565 };
	h = ext::pvr::compile( desc );
	EXPECT_EQ( h.cmd, 0x8084000Au );
	EXPECT_EQ( h.mode1, 0xD2000000u );
	EXPECT_EQ( h.mode2, 0x20800000u | ( 1u << 13 ) | ( 4u << 8 ) | ( 1u << 6 ) | ( 3u << 3 ) | 2u );
	EXPECT_EQ( h.mode3, ( 1u << 27 ) | ( 0x8000u >> 3 ) );
})

#if UF_USE_DC_TEXCONV
// the same twiddled order as texconv's, which writes the .dtex files the Dreamcast reads
TEST(PVR_TwiddledOrderMatchesTexconv, {
	const uint32_t sizes[][2] = { { 8, 8 }, { 16, 8 }, { 8, 32 }, { 64, 64 }, { 128, 32 }, { 32, 256 } };
	for ( auto& size : sizes ) {
		const uint32_t w = size[0], h = size[1];
		Twiddler twiddler( w, h );
		int wrong = 0;
		for ( uint32_t i = 0; i < w * h; ++i ) {
			const uint32_t source = twiddler.index( i ); // the texel the i-th twiddled one is
			if ( ext::pvr::twiddled( source % w, source / w, w, h ) != i ) ++wrong;
		}
		EXPECT_EQ( wrong, 0 );
	}
})
#endif

// RGBA8 into each 16-bit format and back: what the format can hold comes back exactly, the rest to its nearest step
TEST(PVR_TexelsConvertAndUnpack, {
	const uint32_t w = 16, h = 8;
	uf::stl::vector<uint8_t> rgba( w * h * 4 );
	for ( uint32_t i = 0; i < rgba.size(); ++i ) rgba[i] = (uint8_t) ( i * 37 + 11 );
	const ext::pvr::Pixel pixels[] = { ext::pvr::Pixel::ARGB1555, ext::pvr::Pixel::RGB565, ext::pvr::Pixel::ARGB4444 };
	for ( auto pixel : pixels ) {
		uf::stl::vector<uint16_t> twiddled( w * h ), linear( w * h );
		ext::pvr::convert( rgba.data(), w, h, pixel, true, twiddled.data() );
		ext::pvr::convert( rgba.data(), w, h, pixel, false, linear.data() );
		int worst = 0;
		for ( uint32_t y = 0; y < h; ++y ) for ( uint32_t x = 0; x < w; ++x ) {
			EXPECT_EQ( twiddled[ext::pvr::twiddled( x, y, w, h )], linear[y * w + x] );
			uint8_t back[4];
			ext::pvr::unpack( linear[y * w + x], pixel, back );
			const uint8_t* p = &rgba[( y * w + x ) * 4];
			for ( int c = 0; c < 3; ++c ) worst = std::max( worst, std::abs( (int) back[c] - (int) p[c] ) );
			if ( pixel == ext::pvr::Pixel::ARGB4444 ) worst = std::max( worst, std::abs( (int) back[3] - (int) p[3] ) );
			if ( pixel == ext::pvr::Pixel::ARGB1555 ) EXPECT_EQ( back[3], p[3] >= 128 ? 255 : 0 );
			if ( pixel == ext::pvr::Pixel::RGB565 ) EXPECT_EQ( back[3], 255 );
		}
		EXPECT_LE( worst, pixel == ext::pvr::Pixel::ARGB4444 ? 9 : 5 ); // half a step: 17/2 (4 bits), 255/31/2 (5 bits)
	}
	uint8_t white[4];
	ext::pvr::unpack( 0xFFFF, ext::pvr::Pixel::ARGB4444, white );
	EXPECT_TRUE( white[0] == 255 && white[1] == 255 && white[2] == 255 && white[3] == 255 );
	EXPECT_EQ( ext::pvr::argb( 1.0f, 0.5f, 0.0f, 1.0f ), 0xFFFF8000u );
	EXPECT_EQ( ext::pvr::argb( 2.0f, -1.0f, 0.0f, 0.0f ), 0x00FF0000u );
})

// video memory: 32-byte places, first fit, neighbours merged when let go, written where it says
TEST(PVR_VideoMemoryArena, {
	ext::pvr::vram::initialize();
	const size_t whole = ext::pvr::vram::available();
	EXPECT_EQ( whole, ext::pvr::vram::SIZE );
	const uint32_t a = ext::pvr::vram::allocate( 100 ), b = ext::pvr::vram::allocate( 64 ), c = ext::pvr::vram::allocate( 32 );
	EXPECT_EQ( a % 32, 0u ); EXPECT_EQ( b, a + 128 ); EXPECT_EQ( c, b + 64 );
	const uint16_t texels[4] = { 1, 2, 3, 4 };
	ext::pvr::vram::write( b, texels, sizeof( texels ) );
	EXPECT_EQ( memcmp( ext::pvr::vram::memory() + b, texels, sizeof( texels ) ), 0 );

	ext::pvr::vram::release( b );
	EXPECT_EQ( ext::pvr::vram::allocate( 64 ), b ); // its hole, first
	ext::pvr::vram::release( a ); ext::pvr::vram::release( b ); ext::pvr::vram::release( c );
	EXPECT_EQ( ext::pvr::vram::available(), whole );
	EXPECT_EQ( ext::pvr::vram::allocate( whole ), a ); // all merged back into one
	EXPECT_EQ( ext::pvr::vram::allocate( 32 ), ext::pvr::vram::NONE );
	ext::pvr::vram::destroy();
})

#if !UF_ENV_DREAMCAST
#include <uf/ext/pvr/reference.h>

namespace {
	ext::pvr::Vertex corner( float x, float y, float z, uint32_t argb, float u, float v, bool last ) {
		ext::pvr::Vertex k;
		k.flags = ext::pvr::pcw::VERTEX | ( last ? ext::pvr::pcw::END_OF_STRIP : 0 );
		k.x = x; k.y = y; k.z = z; k.u = u; k.v = v; k.argb = argb;
		return k;
	}
	// a rectangle as a strip of four (top left, top right, bottom left, bottom right: both triangles clockwise on the screen), its UVs 0 to 1
	void rectangle( ext::pvr::Frame& frame, const ext::pvr::HeaderDesc& desc, float x0, float y0, float x1, float y1, float z, uint32_t argb ) {
		frame.add( desc.list, ext::pvr::compile( desc ) );
		frame.add( desc.list, corner( x0, y0, z, argb, 0, 0, false ) );
		frame.add( desc.list, corner( x1, y0, z, argb, 1, 0, false ) );
		frame.add( desc.list, corner( x0, y1, z, argb, 0, 1, false ) );
		frame.add( desc.list, corner( x1, y1, z, argb, 1, 1, true ) );
	}
	int count( const uf::raster::Buffer<uint32_t>& image, uint32_t argb ) { return (int) std::count( image.data.begin(), image.data.end(), argb ); }
	ext::pvr::Frame small() { ext::pvr::Frame frame; frame.width = 64; frame.height = 64; return frame; }
	int channel( uint32_t argb, int shift ) { return ( argb >> shift ) & 255; }
}

// a strip of an opaque rectangle covers its pixels and nothing else
TEST(PVRReference_OpaqueStripFillsItsRectangle, {
	auto frame = small();
	ext::pvr::HeaderDesc desc;
	rectangle( frame, desc, 10, 5, 30, 25, 0.5f, 0xFFFF0000 );
	uf::raster::Buffer<uint32_t> image;
	ext::pvr::reference::draw( frame, NULL, image );
	EXPECT_EQ( count( image, 0xFFFF0000 ), 400 );
	EXPECT_EQ( image.at( 10, 5 ), 0xFFFF0000u ); EXPECT_EQ( image.at( 29, 24 ), 0xFFFF0000u );
	EXPECT_EQ( image.at( 30, 24 ), 0xFF000000u ); EXPECT_EQ( image.at( 9, 5 ), 0xFF000000u );
})

// the nearer one (the larger 1/w) is kept whichever is sent first
TEST(PVRReference_DepthKeepsTheNearer, {
	for ( int flip = 0; flip < 2; ++flip ) {
		auto frame = small();
		ext::pvr::HeaderDesc desc;
		if ( flip ) { rectangle( frame, desc, 0, 0, 32, 32, 0.1f, 0xFF0000FF ); rectangle( frame, desc, 16, 16, 48, 48, 0.5f, 0xFFFF0000 ); }
		else { rectangle( frame, desc, 16, 16, 48, 48, 0.5f, 0xFFFF0000 ); rectangle( frame, desc, 0, 0, 32, 32, 0.1f, 0xFF0000FF ); }
		uf::raster::Buffer<uint32_t> image;
		ext::pvr::reference::draw( frame, NULL, image );
		EXPECT_EQ( image.at( 20, 20 ), 0xFFFF0000u );
		EXPECT_EQ( image.at( 5, 5 ), 0xFF0000FFu );
		EXPECT_EQ( count( image, 0xFFFF0000 ), 32 * 32 );
	}
})

// a strip winds one way: its every other triangle is turned, so culling takes all of it or none
TEST(PVRReference_CullsAStripAsItWinds, {
	for ( int cull = 0; cull < 2; ++cull ) {
		auto frame = small();
		ext::pvr::HeaderDesc desc;
		desc.cull = cull ? ext::pvr::Cull::CW : ext::pvr::Cull::CCW;
		rectangle( frame, desc, 10, 10, 30, 30, 0.5f, 0xFF00FF00 );
		uf::raster::Buffer<uint32_t> image;
		ext::pvr::reference::draw( frame, NULL, image );
		EXPECT_EQ( count( image, 0xFF00FF00 ), cull ? 0 : 400 );
	}
})

// a twiddled texture in video memory, nearest: each 8 x 8 pixels of a 64 x 64 rectangle is one texel of an 8 x 8 texture
TEST(PVRReference_ReadsTwiddledTextures, {
	ext::pvr::vram::initialize();
	uf::stl::vector<uint8_t> rgba( 8 * 8 * 4 );
	for ( uint32_t y = 0; y < 8; ++y ) for ( uint32_t x = 0; x < 8; ++x ) { uint8_t* p = &rgba[( y * 8 + x ) * 4]; p[0] = x * 32; p[1] = y * 32; p[2] = 128; p[3] = 255; }
	uf::stl::vector<uint16_t> texels( 64 );
	ext::pvr::convert( rgba.data(), 8, 8, ext::pvr::Pixel::RGB565, true, texels.data() );
	const uint32_t at = ext::pvr::vram::allocate( 128 );
	ext::pvr::vram::write( at, texels.data(), 128 );

	auto frame = small();
	ext::pvr::HeaderDesc desc;
	desc.texture.enabled = true;
	desc.texture.layout = { at, 8, 8, ext::pvr::Pixel::RGB565 };
	desc.texture.filter = ext::pvr::Filter::NEAREST;
	desc.texture.shading = ext::pvr::Shading::REPLACE;
	rectangle( frame, desc, 0, 0, 64, 64, 0.5f, 0xFFFFFFFF );
	uf::raster::Buffer<uint32_t> image;
	ext::pvr::reference::draw( frame, ext::pvr::vram::memory(), image );
	int wrong = 0;
	for ( uint32_t y = 0; y < 64; ++y ) for ( uint32_t x = 0; x < 64; ++x ) {
		uint8_t expected[4];
		ext::pvr::unpack( texels[ext::pvr::twiddled( x / 8, y / 8, 8, 8 )], ext::pvr::Pixel::RGB565, expected );
		const uint32_t pixel = image.at( x, y );
		if ( channel( pixel, 16 ) != expected[0] || channel( pixel, 8 ) != expected[1] || channel( pixel, 0 ) != expected[2] ) ++wrong;
	}
	EXPECT_EQ( wrong, 0 );
	ext::pvr::vram::destroy();
})

// a VQ texture: a codebook of 2 x 2 texel entries (twiddled within), a byte for each 2 x 2 (twiddled)
TEST(PVRReference_ReadsVQTextures, {
	ext::pvr::vram::initialize();
	uf::stl::vector<uint8_t> bytes( 2048 + 16, 0 );
	uint16_t* codebook = (uint16_t*) bytes.data();
	for ( int e = 0; e < 16; ++e ) for ( int k = 0; k < 4; ++k ) codebook[e * 4 + k] = (uint16_t) ( ( e << 11 ) | ( k << 5 ) | 31 ); // RGB565: red the entry, green the texel in it
	for ( uint32_t by = 0; by < 4; ++by ) for ( uint32_t bx = 0; bx < 4; ++bx ) bytes[2048 + ext::pvr::twiddled( bx, by, 4, 4 )] = (uint8_t) ( by * 4 + bx );
	const uint32_t at = ext::pvr::vram::allocate( bytes.size() );
	ext::pvr::vram::write( at, bytes.data(), bytes.size() );

	auto frame = small();
	ext::pvr::HeaderDesc desc;
	desc.texture.enabled = true;
	desc.texture.layout = { at, 8, 8, ext::pvr::Pixel::RGB565, true, true };
	desc.texture.filter = ext::pvr::Filter::NEAREST;
	desc.texture.shading = ext::pvr::Shading::REPLACE;
	rectangle( frame, desc, 0, 0, 64, 64, 0.5f, 0xFFFFFFFF );
	uf::raster::Buffer<uint32_t> image;
	ext::pvr::reference::draw( frame, ext::pvr::vram::memory(), image );
	int wrong = 0;
	for ( uint32_t y = 0; y < 64; ++y ) for ( uint32_t x = 0; x < 64; ++x ) {
		const uint32_t tx = x / 8, ty = y / 8;
		uint8_t expected[4];
		ext::pvr::unpack( codebook[( ( ty / 2 ) * 4 + tx / 2 ) * 4 + ( ( tx & 1 ) << 1 | ( ty & 1 ) )], ext::pvr::Pixel::RGB565, expected );
		const uint32_t pixel = image.at( x, y );
		if ( channel( pixel, 16 ) != expected[0] || channel( pixel, 8 ) != expected[1] ) ++wrong;
	}
	EXPECT_EQ( wrong, 0 );
	ext::pvr::vram::destroy();
})

// translucent: half red over blue is half of each; sorted for each pixel, the order sent does not matter
TEST(PVRReference_BlendsAndSortsTranslucent, {
	auto draw = []( bool nearFirst, bool autosort ) {
		auto frame = small();
		frame.autosort = autosort;
		ext::pvr::HeaderDesc opaque;
		rectangle( frame, opaque, 0, 0, 64, 64, 0.01f, 0xFF0000FF );
		ext::pvr::HeaderDesc glass;
		glass.list = ext::pvr::List::TRANSLUCENT;
		glass.alpha = true;
		glass.source = ext::pvr::Blend::SOURCE_ALPHA; glass.destination = ext::pvr::Blend::INVERSE_SOURCE_ALPHA;
		if ( nearFirst ) { rectangle( frame, glass, 0, 0, 32, 64, 0.5f, 0x80FF0000 ); rectangle( frame, glass, 0, 0, 64, 32, 0.25f, 0x8000FF00 ); }
		else { rectangle( frame, glass, 0, 0, 64, 32, 0.25f, 0x8000FF00 ); rectangle( frame, glass, 0, 0, 32, 64, 0.5f, 0x80FF0000 ); }
		uf::raster::Buffer<uint32_t> image;
		ext::pvr::reference::draw( frame, NULL, image );
		return image;
	};
	auto image = draw( false, true );
	const uint32_t half = image.at( 10, 50 ); // red over blue
	EXPECT_NEAR( channel( half, 16 ), 128, 1 ); EXPECT_EQ( channel( half, 8 ), 0 ); EXPECT_NEAR( channel( half, 0 ), 127, 1 );
	const uint32_t both = image.at( 10, 10 ); // red (near) over green over blue
	EXPECT_NEAR( channel( both, 16 ), 128, 1 ); EXPECT_NEAR( channel( both, 8 ), 64, 1 ); EXPECT_NEAR( channel( both, 0 ), 64, 1 );
	EXPECT_TRUE( draw( true, true ).data == image.data );
	EXPECT_FALSE( draw( true, false ).data == image.data ); // as sent: green ends up over red
	EXPECT_TRUE( draw( false, false ).data == image.data );
})

// punch-through: a pixel whose alpha is under the reference is not drawn
TEST(PVRReference_PunchThroughDropsUnderTheReference, {
	for ( int above = 0; above < 2; ++above ) {
		auto frame = small();
		frame.punchThrough = 128;
		ext::pvr::HeaderDesc desc;
		desc.list = ext::pvr::List::PUNCH_THROUGH;
		desc.alpha = true;
		desc.source = ext::pvr::Blend::SOURCE_ALPHA; desc.destination = ext::pvr::Blend::INVERSE_SOURCE_ALPHA;
		rectangle( frame, desc, 0, 0, 64, 64, 0.5f, above ? 0xFFFFFFFF : 0x40FFFFFF );
		uf::raster::Buffer<uint32_t> image;
		ext::pvr::reference::draw( frame, NULL, image );
		EXPECT_EQ( count( image, 0xFFFFFFFF ), above ? 64 * 64 : 0 );
	}
})
#endif

#endif
