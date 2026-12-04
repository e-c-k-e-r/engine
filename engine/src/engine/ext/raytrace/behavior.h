#pragma once

#include <uf/config.h>
#include <uf/ext/ext.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/math/vector.h>
#include <uf/utils/graphic/graphic.h>


namespace ext {
	namespace RayTraceSceneBehavior {
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			bool bound = false; // (the scene's acceleration structures were made once)

			uint32_t epoch = 0; // (counts the times what is traced changed: the instances, their matrices, which are not opaque)

			// what the history of the paths is of: the frames of a view that did not change (what is hashed of the view, the lights and what is traced), made by the scene's uniforms once a frame
			struct {
				uint64_t frame = 0xFFFFFFFFFFFFFFFFull;
				uint64_t hash = 0;
				uint32_t count = 0;
			} accumulation;

			struct {
				float maxDistance = 256.0;  // the farthest a ray goes (what is farther is the sky)
				float lightClearance = 0.75; // what is within this far of a light is not in the way of a ray to it (a bulb is in a fixture, which a map puts about the light's place)
				uint32_t checker = 1;       // the tiles of the frame (16 x 16) are traced one in this many frames, and keep the light they had in the others (0 and 1: all of them, every frame): what is kept is not as fresh, and the paths cost as much less
				float fireflies = 16.0;     // how far above what a place has had of the light of the paths (its mean, and so many times how much it has varied) a new sample may be (0: any): a rare path that finds something small and bright is a firefly that stays frames otherwise
				float skyLight = 0.0;       // how much of the sky's cube the paths find (the ambient light is always found): the cube is a picture, and the ambient is what the scene says the sky gives

				uint32_t samples = 1;       // paths a pixel a frame
				uint32_t paths = 1;         // places a path meets
				uint32_t temporal = 0;      // frames that what the paths make is kept for (the weight of the frame's own is 1 / this at the least): 0 for none
				bool bakedGI = true;        // what a lightmap has is all the light that comes to its place (a Source map's), so the paths stop at it and a surface that has one needs none of its own
				bool accumulate = false;    // a view that stands still is the mean of its frames (a reference: what the paths converge to)
				uint32_t accumulateLimit = 0; // the frames that the mean is of at the most (0: all of them)
				bool rebuild = false;
			} settings;
		);
	}
}