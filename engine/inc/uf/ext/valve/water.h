#pragma once

#include <uf/config.h>
#include <uf/utils/memory/string.h>

namespace ext {
	namespace valve {
		// a Source surface is water if its material is `Water` or compiled as water (`%compilewater`)
		bool UF_API isWater( const uf::stl::string& shader, int compileWater, bool hasAboveWater );

		// water to PBR: surface tint and absorption per metre (-ln(colour) / distance, as KHR_materials_volume)
		struct UF_API Water {
			float tint[3] = { 1.0f, 1.0f, 1.0f };
			float absorption[3] = { 0.0f, 0.0f, 0.0f };
			float fogColor[3] = { 0.1f, 0.1f, 0.06f };
			float fogEnd = 3.81f; // metres
			bool above = true;
		};
		Water UF_API water( const uf::stl::string& color, const uf::stl::string& fogColor, float fogEnd, bool above );
		// "{25 25 15}" (of 255) or "[0.1 0.1 0.06]" (of 1) as 0-1, false unless three
		bool UF_API colorOf( const uf::stl::string& value, float out[3] );
	}
}
