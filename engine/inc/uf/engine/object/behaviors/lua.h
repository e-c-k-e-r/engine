#pragma once

#include <uf/config.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>

namespace uf {
	namespace LuaBehavior {
		UF_BEHAVIOR_DEFINE_TYPE();
		UF_BEHAVIOR_DEFINE_TRAITS();
		UF_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			uf::stl::vector<LUA_FUN> initialize;
			uf::stl::vector<LUA_FUN> tick;
			// how each of the tick closures may be skipped (parallel to `tick`): ent:bind("tick", fn, { sleeps = true }). A closure that returns exactly `false` is put to sleep and not
			// called (no sol call, no Lua) until the entity is woken: a collision, a hook queued for it, a component added or removed, ent:wake() (see uf::Component::wake). One that
			// returns a number of seconds sleeps for that long at most (`return 0.5`), for what has to look at the clock
			struct TickOptions {
				bool sleeps = false;
				uint32_t sleptAt = (uint32_t) -1; // the wake token it went to sleep at
			};
			uf::stl::vector<TickOptions> tickOptions;
			uf::stl::vector<LUA_FUN> render;
			uf::stl::vector<LUA_FUN> destroy;
		);
	}
}