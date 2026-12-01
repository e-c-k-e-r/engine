#pragma once

#include <uf/config.h>
#include <uf/utils/memory/string.h>

namespace ext {
	namespace valve {
		// What a Source material reflects of its surroundings is `$envmap` (a cubemap) by `$envmaptint` (and by a mask, which is not taken here): a PBR material has a roughness (how blurred, a cubemap of a map is a few texels)
		// and a metallic (how much, and in what colour: a metal's reflection is its own). `tint` is the mean of `$envmaptint`: "[.25 .25 .25]" (0 to 1), "{64 64 64}" (0 to 255), a single number, and 1 (Source's own
		// default) for what is empty or is not one
		float UF_API envmapTint( const uf::stl::string& value );
		// the roughness is at most `roughness`, and the metallic at least `tint * metallicPerTint` (to 1): what the material had already, when it is more glossy or more metallic, is kept
		struct UF_API EnvmapMaterial { float roughness = 1.0f, metallic = 0.0f; };
		EnvmapMaterial UF_API envmapMaterial( float tint, float roughness, float metallicPerTint, float currentRoughness, float currentMetallic );
	}
}
