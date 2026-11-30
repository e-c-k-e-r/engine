#pragma once

#include <uf/config.h>

namespace ext {
	namespace valve {
		// How a Source light falls off, as the compiler (VRAD, `ParseLightGeneric` and `SetLightFalloffParams`) makes it: the light at a distance d (in Source units, never less than 1) is 1 / (constant + linear * d + quadratic * d^2) of its brightness,
		// and its `_light` brightness is the one it has at 100 units unless it is given by the distances (`_fifty_percent_distance`, `_zero_percent_distance`), when it is the one at 0.
		struct UF_API LightFalloff {
			float constant = 0.0f, linear = 0.0f, quadratic = 1.0f;
			float scale = 1.0f; // what the brightness is multiplied by for it to be the one at distance 0 (the one at 100 units times this)
			bool keyed = false; // false for the default (quadratic only, brightness at 100 units: what the engine's own falloff is made to be)
		};
		// from the keys of the entity: `constant`, `linear`, `quadratic` (`_constant_attn`...; all 0 is the default), `fifty` and `zero` (the two distances, 0 for none)
		LightFalloff UF_API lightFalloff( float constant, float linear, float quadratic, float fifty, float zero );
		// the distance (in Source units) past which the falloff, 1 / (constant + linear * d + quadratic * d^2), is under `cutoff` (`limit` when it never is)
		float UF_API lightRange( const LightFalloff& falloff, float cutoff, float limit );
	}
}
