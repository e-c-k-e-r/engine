#pragma once

#include <uf/config.h>
#include <uf/engine/ext.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/math/vector.h>
#include <uf/utils/graphic/graphic.h>

namespace ext {
	namespace ExtSceneBehavior {
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			struct {
				uint32_t textures2D = 512;
				uint32_t texturesCube = 128;
				uint32_t textures3D = 128;
			} max;
			struct {
				bool enabled = true;
				uint32_t max = 256;
				pod::Vector4f ambient = {0,0,0,1};
				pod::Vector4f specular = {1,1,1,1};
				float exposure = 1.0f;
				float gamma = 1.0f;
				bool useLightmaps = true;
			} light;
			struct {
				float threshold = 1.0f;
				float smoothness = 1.0f;
				uint32_t size = 1;
				bool outOfDate = true;
			} bloom;
			struct {
				float distance = 7.5f; // 5 to 10
				float range = 40.0f; // 30 to 50
				float maxCoc = 0.6f; // 0.5 to 0.7
				float nearPlane = 0.0f; // (the camera's, which the uniform was made with: not `near`, which windows.h makes nothing of)
				bool autofocus = true; // the distance that is in focus is where the middle of the frame is, and not `distance`
				float speed = 4.0f; // (a second: how fast it gets there, as a rate: 4 is most of the way in half a second)
				float skyScale = 0.0f; // (the scale of the sky's camera, which the distance of what it draws is made the world's by: 0 for a scene that has none)
				size_t skyFrame = 0; // (when it was looked for: the entity is found by a name, which is not for every frame)
				uint64_t last = 0; // (when the uniform was made, in nanoseconds)
				bool outOfDate = true;
			} dof;
			struct {
				bool enabled = true;
				int samples = 4;
				int max = 8;
				uint32_t update = 4;
				uint32_t refresh = 600; // (frames: a map is drawn again after this long without a reason, 0 for never)
				bool cache = true; // (a map that nothing changed in the reach of is not drawn again)
				uint32_t typeMap = 1;
			} shadow;
			struct {
				uint32_t mode;
				uint32_t scalar;
				pod::Vector4f parameters = {0,0,0,0};
				int8_t time = 3;
				
				bool invalidated = true;

				uint32_t frameAccumulate = 0;
				uint32_t frameAccumulateLimit = 0;
				bool frameAccumulateReset = false;
				bool init3D = true;
			} shader;
			struct {
				pod::Vector3f color = {1,1,1};
				float stepScale = 16.0f;
				float absorbtion = 0.85f;
				pod::Vector2f range = {};
				struct {
					pod::Vector4f offset = {};
					float timescale = 0.5f; 
					float threshold = 0.5f; 
					float multiplier = 5.0f;
					float scale = 50.0f;
				} density;
			} fog;
			struct {
				struct {
					uf::stl::string filename = "/textures/skybox/%d.png";
				} box;
			} sky;

			struct {
				float scale = 1.0f;
			} framebuffer;
		);

		void bindBuffers( uf::Object&, const uf::stl::string&, const uf::stl::string&, const uf::stl::string& );
		void bindBuffers( uf::Object&, uf::renderer::Graphic&, const uf::stl::string&, const uf::stl::string&, const uf::stl::string& );
		
		void bindBuffers( uf::Object&, uf::renderer::Graphic&, uf::renderer::RenderMode&, const uf::stl::string& = "compute", const uf::stl::string& = "deferred" );
	}
}