#pragma once

#include <uf/ext/pvr/stream.h>
#include <uf/utils/raster/raster.h>

// the PC's PVR: draws a frame of TA parameters as the PVR would, with uf::raster (.agents/PVR.md)
// what it does: strips (every other triangle turned, so a strip winds one way), depth on 1/w, culling as wound on the screen, the opaque list,
// then punch-through (alpha against the reference), then translucent (sorted for each pixel, or as sent); textures read from video memory
// (16-bit texels, twiddled or not, VQ, the top level of a mipmapped one; nearest or bilinear), the four shading modes, the offset colour, blending
// not yet: fog, mipmap levels, modifier volumes, palettes, YUV, bump maps, sprites, intensity colours, 16-bit UVs, user clipping
namespace ext {
	namespace pvr {
		namespace reference {
			// out: ARGB, frame.width x frame.height; vram: video memory as the PVR reads it (vram::memory())
			void UF_API draw( const Frame& frame, const uint8_t* vram, uf::raster::Buffer<uint32_t>& out );
		}
	}
}
