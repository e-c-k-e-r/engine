#pragma once

#include <uf/config.h>
#include <uf/utils/memory/string.h>

namespace ext {
	namespace valve {
		// source reflects `$envmap` by `$envmaptint`, a pbr material has roughness and metallic instead
		float UF_API envmapTint( const uf::stl::string& value );
		// roughness at most `roughness`, metallic at least `tint * metallicPerTint`
		struct UF_API EnvmapMaterial { float roughness = 1.0f, metallic = 0.0f; };
		EnvmapMaterial UF_API envmapMaterial( float tint, float roughness, float metallicPerTint, float currentRoughness, float currentMetallic );
	}
}
