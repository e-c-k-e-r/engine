#pragma once

#include <uf/config.h>
#include <uf/ext/ext.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/math/vector.h>

namespace ext {
	namespace PlayerMovementBehavior {
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			struct Settings {
				float crouch = -1.0f;
				float rotate = 1.0f;
				float move = 4.0f;
				float run = 8.0f;
				float walk = 1.0f;
				float friction = 0.8f;
				float air = 1.0f;
				float stepHeight = 0.45f; // the game's 18 units
				bool strafe = true;
				pod::Vector3f jump = {0, 8, 0};
				float swim = 3.0f;
				float climb = 3.0f; // m/s: how fast it climbs a ladder
			} settings;

			bool walking = false;
			bool running = false;
			bool crouching = false;
			bool floored = true;
			bool noclipped = false;
			bool deltaCrouch = false;
			bool swimming = false;
			bool climbing = false; // it is on a ladder
			pod::Vector3f ladder = {}; // the way the ladder it is on faces
			bool useHeld = false;
			float mounting = 0.0f;
			pod::Vector3f mountAt = {}, mountOther = {};
			float release = 0.0f;
			bool settling = false;
		);
	}
}