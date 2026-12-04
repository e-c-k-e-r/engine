
#undef OPAQUE

namespace pod {
	struct UF_API Material {
		struct AlphaMode {
			static constexpr int32_t NONE = -1;
			static constexpr int32_t OPAQUE = 0;
			static constexpr int32_t BLEND = 1;
			static constexpr int32_t MASK = 2;
			static constexpr int32_t EMISSIVE = 3;
		};

		struct CullMode {
			static constexpr int32_t DEFAULT = -1;
			static constexpr int32_t NONE = 0;
		};

		pod::Vector4f colorBase = { 0, 0, 0, 0 };
		pod::Vector4f colorEmissive = { 0, 0, 0, 0 };
		
		float factorMetallic = 0.0f;
		float factorRoughness = 1.0f;
		float factorOcclusion = 1.0f;
		float factorAlphaCutoff = 0.0f;

		int32_t indexAlbedo = -1;
		int32_t indexNormal = -1;
		int32_t indexEmissive = -1;
		int32_t indexOcclusion = -1;

		int32_t indexMetallicRoughness = -1;
		int32_t indexCubemap = -1;
		int32_t modeCull = -1;
		int32_t modeAlpha = -1;

		// glTF's KHR_materials_transmission, _ior and _volume: how much of what the surface scatters goes through it instead (the share of its diffuse, by `indexTransmission`'s red where it has a map), the index of refraction of
		// the dielectric (the surface reflects ((ior - 1) / (ior + 1))^2 of the light that comes straight at it: 0.04 for the 1.5 that is the default), and how thick the volume is that it bounds (0 is a thin surface, which the
		// light goes through in the way it came; more is a solid, which it bends). Only the paths of `rt` follow it
		float factorTransmission = 0.0f;
		float factorIor = 1.5f;
		float factorThickness = 0.0f;
		int32_t indexTransmission = -1;

		// what a solid absorbs of the light in each colour in a metre (glTF's KHR_materials_volume attenuationColor and attenuationDistance: -ln(colour) / distance): the light that goes a distance d in it is dimmer by exp(-absorption * d)
		pod::Vector4f factorAbsorption = { 0, 0, 0, 0 };
	};
	
	struct UF_API Texture {
		int32_t index = -1;
		int32_t sampler = -1;
		int32_t remap = -1;
		float blend = 0;

		pod::Vector4f lerp = {0, 0, 1, 1};
	};

	struct UF_API Light {
		pod::Matrix4f view;
		pod::Matrix4f projection;

		pod::Vector3f position;
		alignas(4) float range = 0.0f;
		pod::Vector3f color;
		alignas(4) float intensity = 0.0f;

		int32_t type = 0;
		int32_t typeMap = 0;
		int32_t indexMap = -1;
		float depthBias = 0;

		// a spot: the way it points (world space) and the cosines of the half angles of its cone, the outer one (there is no light beyond it) and the inner one (the light is whole within it), with the light between them raised to `exponent`.
		// A light with no cone has cosOuter at -1. (The graph's cache keeps these as they are, with the size of this struct: the reader takes the size of the lights it finds, see decode.cpp)
		pod::Vector3f direction = { 0, 0, 1 };
		alignas(4) float cosOuter = -1.0f;
		alignas(4) float cosInner = -1.0f;
		alignas(4) float exponent = 1.0f;
		// a directional light (the sun, type 4: `direction` is the way its light travels) with a shadow map per cascade has an entry for each, which lights the points whose distance from the eye is between these two (cascadeFar at 0: the entry lights them all)
		alignas(4) float cascadeNear = 0.0f;
		alignas(4) float cascadeFar = 0.0f;
		// a sun's spread: the angle, in radians, its disc takes in the sky (Source's `SunSpreadAngle`, 0 for a hard shadow), which softens its shadows
		alignas(4) float spread = 0.0f;
		// a point or spot light's falloff, 1 / (attenuation[0] + attenuation[1] * d + attenuation[2] * d^2) with d in metres (held at a centimetre at the least): all 0 is the engine's own, 1 / (1 + d^2). An importer says what its format's falloff is in these
		alignas(4) float attenuation[3] = {};
	};
	static_assert( sizeof(pod::Light) == 224, "the light buffer is read by the shaders (structs.slangh) and by the graph cache: change both" );
	//
	struct UF_API Skin {
		uf::stl::string name = "";

		uf::stl::vector<int32_t> joints;
		uf::stl::vector<pod::Matrix4f> inverseBindMatrices;

		// a pose: the joints are where their nodes were put, not at the bind pose, whether or not an animation is playing. It does not change after that, so the joints' matrices are made once (`settled`; make it false to have them made again)
		bool posed = false;
		bool settled = false;
	};

	struct UF_API Bone {
		pod::Vector3f start;
		pod::Vector3f end;
	};

	struct UF_API Animation {
		struct Sampler {
			uf::stl::string interpolator;
			uf::stl::vector<float> inputs;
			uf::stl::vector<pod::Vector4f> outputs;
		};

		struct Channel {
			uf::stl::string path;
			int32_t node;
			uint32_t sampler;
		};

		uf::stl::string name = "";
		uf::stl::string path = "";

		uf::stl::vector<Sampler> samplers;
		uf::stl::vector<Channel> channels;
		float start = std::numeric_limits<float>::max();
		float end = std::numeric_limits<float>::min();
		float cur = 0;
	};
	//
	struct UF_API Node {
		uf::stl::string name = "";

		int32_t index = -1;
		int32_t parent = -1;
		int32_t mesh = -1;
		int32_t skin = -1;
		int32_t object = -1;
		uf::stl::vector<int32_t> children;

		uf::Object* entity = NULL;
		pod::Transform<> transform;
		uf::Serializer metadata;
	};

	struct UF_API ImageTexture {
		uf::Image data;
		uf::renderer::Texture2D handle;
	};

}

namespace pod {
	struct StreamRegion {
		uf::stl::string filename = "";
		size_t offset = 0;
		size_t length = 0;
	};

	struct AnimationStream {
		struct SamplerStream {
			pod::StreamRegion inputs;
			pod::StreamRegion outputs;
		};
		uf::stl::vector<SamplerStream> samplers;
	};

	struct MeshStream {
		uf::stl::vector<pod::StreamRegion> buffers;
	};

	struct SkinStream {
		pod::StreamRegion inverseBindMatrices;
	};

	struct ImageStream {
		pod::StreamRegion buffer;
	};

	struct BvhStream {
		pod::StreamRegion buffer;
	};
}