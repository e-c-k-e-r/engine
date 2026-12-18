#pragma once

#include <uf/config.h>
#include <uf/ext/ext.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/property/property.h>

namespace uf { namespace record { class Writer; class Reader; } }

// what breaks (Source's func_breakable, a prop with health): as its Health dies, as it is told Break, by what hits it hard enough (damage: how fast it came
// times the mass that hit, scaled). Broken: OnBreak (by what broke it), its sound where it is, and it is gone from sight and from the world's bodies (kept
// so, in its record); the engine's Kill takes it out without any of that. It ticks only as something touches it
namespace ext {
	namespace BreakableBehavior {
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			bool impact = true; // what hits it hurts it
			float minSpeed = 4.5f; // metres a second it is hit at, at least
			float scale = 1.0f; // of an impact's damage
			bool immediate = false; // its first impact breaks it
			uf::stl::string sound; // a SoundRef, as it breaks

			// what it is doing (not properties)
			struct {
				bool broken = false;
				size_t breaker = 0;
				int8_t shown = -1; // (whether it is hidden and out of the world's bodies, once it can be: -1 not yet)
				double looked = -1.0; // (the physics' clock as it last read its body's touches)
			} run;
			bool loaded = false;

			static const uf::property::Table& properties();
			void pack( uf::Object&, uf::record::Writer& );
			void unpack( uf::Object&, uf::record::Reader& );
		);
		// it is hit by something at a speed (metres a second): its damage, as its settings say; true where that hurt it
		bool hit( uf::Object&, uf::Entity& other, float approach );
		// it breaks, by `breaker` (a uid): false where it was broken already
		bool breaks( uf::Object&, size_t breaker = 0 );
	}
}
