#pragma once
#if UF_USE_LGS
#include <uf/config.h>
#include <uf/utils/mesh/mesh.h>
#include <uf/engine/graph/graph.h>

namespace impl {	
	// a Dark Engine unit is a foot (the game's sound library takes its units to metres at 0.3048, its gravity is 32 of them a second squared, its player 6.0 high and 1.2 wide). The art is made big against that, a door is 10.5 high: it is the game's own proportion
	const float darkToMeters = 0.3048f;
	const float darkGravity = 32.0f * darkToMeters / 100.0f; // (a gravity property is a percentage of the game's 32 units a second squared: metres a second squared for each percent)
	typedef uf::Meshlet_T<uf::graph::mesh::Skinned, uint32_t> Meshlet;

	inline float findWrap( float x ) {
		return -64.0f * std::floor(x / 64.0f);
	};

	inline void encodeRGBE(const pod::Vector3f& color, uint8_t* out) {
		float maxColor = std::max({ color.x, color.y, color.z });

		if ( maxColor < 1e-6f ) {
			out[0] = 0;
			out[1] = 0;
			out[2] = 0;
			out[3] = 0;
			return;
		}

		int exponent;
		float mantissa = std::frexp(maxColor, &exponent);

		float scale = std::exp2(-(float)(exponent));
		pod::Vector3f rgb = color * scale;

		out[0] = (uint8_t)(std::clamp(rgb.x * 255.f, 0.f, 255.f));
		out[1] = (uint8_t)(std::clamp(rgb.y * 255.f, 0.f, 255.f));
		out[2] = (uint8_t)(std::clamp(rgb.z * 255.f, 0.f, 255.f));
		out[3] = (uint8_t)(std::clamp(exponent + 128, 0, 255));
	}

	inline pod::Vector3f hsvToRgb(float h, float s, float v) {
		if (s <= 0.0f) return {v, v, v};

		h = std::fmod(h, 1.0f) * 6.0f;
		int i = (int)std::floor(h);
		float f = h - (float)i;

		float p = v * (1.0f - s);
		float q = v * (1.0f - s * f);
		float t = v * (1.0f - s * (1.0f - f));

		switch (i) {
			case 0: return {v, t, p};
			case 1: return {q, v, p};
			case 2: return {p, v, t};
			case 3: return {p, q, v};
			case 4: return {t, p, v};
			default: return {v, p, q};
		}
	}

	// a light's colour as the game makes it (portal/portal.c portal_convert_hsb_to_rgb, the System Shock 2 branch): the hue, 0 to 1, in 24 steps from red through green to blue with the strongest component brought to one so that a light is not dim, then blended with white by what is left of the saturation
	inline pod::Vector3f hsbToRgb( float hue, float saturation ) {
		const float h = std::clamp( std::floor( ( hue + 1.0f / 48.0f ) * 24.0f ), 0.0f, 24.0f );
		float r, g, b;
		if ( h < 8.0f ) { r = 8.0f - h; g = h; b = 0.0f; }
		else if ( h < 16.0f ) { g = 16.0f - h; b = h - 8.0f; r = 0.0f; }
		else { b = 24.0f - h; r = h - 16.0f; g = 0.0f; }
		const float strongest = 1.0f / std::max( r, std::max( g, b ) );
		const float white = 1.0f - saturation;
		return { r * strongest * saturation + white, g * strongest * saturation + white, b * strongest * saturation + white };
	}

	inline pod::Vector3f convertPos_NewDark( const pod::Vector3f& v, float scale = impl::darkToMeters ) {
		return pod::Vector3f{ v.x, v.z, v.y } * scale;
	}
}
#endif