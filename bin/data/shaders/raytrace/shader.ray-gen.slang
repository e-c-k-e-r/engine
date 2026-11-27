// shader type settings
#define RT 1
#define DEFERRED_SAMPLING 1
#define BUFFER_REFERENCE 1
#define UINT64_ENABLED 1
#define PBR 1
// shader function settings
#define FOG 1

//force it off
#define BARYCENTRIC 0
#define BARYCENTRIC_CALCULATE 0

[[vk::constant_id(0)]] const uint PASSES = 2;
[[vk::constant_id(1)]] const uint TEXTURES = 512;
[[vk::constant_id(2)]] const uint CUBEMAPS = 8;
[[vk::constant_id(3)]] const uint CASCADES = 1;

#include "../common/macros.slangh"
#include "../common/structs.slangh"

struct PushBlock {
	uint pass;
	uint draw;
	uint aux;
};
[[vk::push_constant]] ConstantBuffer<PushBlock> PushConstant;

[[vk::binding(0, 0)]] RaytracingAccelerationStructure tlas;

[[vk::binding(1, 0)]] [[vk::image_format("rgba32f")]] RWTexture2D<float4> outImage;

// the amount of passes the camera holds,
// Slang can't size an array inside of a uniform buffer from a specialization constant (it's kept so it can still be specialized)
struct Camera {
	Viewport viewport[2];
};
[[vk::binding(2, 0)]] ConstantBuffer<Camera> camera;

struct UBO {
	EyeMatrices eyes[2];

	Settings settings;
};
[[vk::binding(3, 0)]] ConstantBuffer<UBO> ubo;

[[vk::binding(4, 0)]] StructuredBuffer<Instance, Std140DataLayout> instances;
[[vk::binding(5, 0)]] StructuredBuffer<InstanceAddresses, Std140DataLayout> addresses;
[[vk::binding(6, 0)]] StructuredBuffer<Object, Std140DataLayout> objects;
[[vk::binding(7, 0)]] StructuredBuffer<Material, Std140DataLayout> materials;
[[vk::binding(8, 0)]] StructuredBuffer<Texture, Std140DataLayout> textures;
[[vk::binding(9, 0)]] StructuredBuffer<Light, Std140DataLayout> lights;

[[vk::binding(10, 0)]] Sampler2D samplerTextures[TEXTURES];
[[vk::binding(11, 0)]] SamplerCube samplerCubemaps[CUBEMAPS];
[[vk::binding(12, 0)]] Sampler3D samplerNoise;
#if VXGI
	[[vk::binding(13, 0)]] Sampler3D voxelId[CASCADES]; // usampler3D in GLSL
	[[vk::binding(14, 0)]] Sampler3D voxelNormal[CASCADES];
	[[vk::binding(15, 0)]] Sampler3D voxelRadiance[CASCADES];
#endif

// the payload that's traced with, shared with the closest hit, any hit and miss shaders
static RayTracePayload payload;

// vertex data is read through physical pointers (`buffer_reference` in GLSL), see populateSurface in functions.slangh

#include "../common/functions.slangh"
#include "../common/light.slangh"
#include "../common/fog.slangh"
#if VXGI
	#include "../common/vxgi.slangh"
#endif

void traceRay( uint rayFlags, uint cullMask, Ray ray, float tMin, float tMax ) {
	RayDesc desc;
	desc.Origin = ray.origin;
	desc.TMin = tMin;
	desc.Direction = ray.direction;
	desc.TMax = tMax;

	TraceRay(tlas, rayFlags, cullMask, 0, 0, 0, desc, payload);
}

void trace( Ray ray, float tMin, float tMax ) {
	uint rayFlags = RAY_FLAG_FORCE_OPAQUE;
	uint cullMask = 0xFF;
	
	payload.hit = false;
	surface.position.eye.z = tMax;
	traceRay(rayFlags, cullMask, ray, tMin, tMax);
}
void trace( Ray ray, float tMin ) {
	uint rayFlags = RAY_FLAG_FORCE_OPAQUE;
	uint cullMask = 0xFF;

	float tMax = ubo.settings.rt.defaultRayBounds.y;
	
	payload.hit = false;
	surface.position.eye.z = tMax;
	traceRay(rayFlags, cullMask, ray, tMin, tMax);
}

void trace( Ray ray ) {
	trace( ray, ubo.settings.rt.defaultRayBounds.x, ubo.settings.rt.defaultRayBounds.y );
}

float shadowFactor( Light light, float def ) {
	Ray ray;
	ray.origin = surface.position.world;
	ray.direction = light.position - ray.origin;

	float tMin = ubo.settings.rt.defaultRayBounds.x;
	float tMax = length(ray.direction) - 0.0001;
	
	ray.direction = normalize(ray.direction);

	uint rayFlags = RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_SKIP_CLOSEST_HIT_SHADER;
	uint cullMask = 0xFF;

	payload.hit = true;
	traceRay(rayFlags, cullMask, ray, tMin, tMax);

	return payload.hit ? 0.0 : 1.0;
}

void directLighting() {
#if VXGI
	indirectLighting();
#endif

	surface.light.rgb += surface.material.albedo.rgb * ubo.settings.lighting.ambient.rgb * surface.material.occlusion; // add ambient lighting
	surface.light.rgb += surface.material.indirect.rgb; // add indirect lighting
#if PBR
	pbr();
#elif LAMBERT
	lambert();
#elif PHONG
	phong();
#endif
	surface.fragment.rgb += surface.light.rgb;
	surface.fragment.a = surface.material.albedo.a;
}

float4 traceStep( Ray ray ) {
	Ray fogRay = ray;
	float eyeDepth = 0;
	float4 outFrag = float4(0);

	// initial condition
	{
		trace( ray );

		if ( payload.hit ) {
			populateSurface( payload );
			directLighting();
		} else if (  0 <= ubo.settings.lighting.indexSkybox && ubo.settings.lighting.indexSkybox < CUBEMAPS ) {
			surface.fragment = samplerCubemaps[ubo.settings.lighting.indexSkybox].SampleLevel( ray.direction, 0 );
			surface.fragment.a = 4096;
			surface.position.eye.z /= 8;
		} else {
			surface.fragment = float4(ubo.settings.lighting.ambient.rgb, 0.5);
		}
	#if FOG
		fog( ray, surface.fragment.rgb, surface.fragment.a );
	#endif
		outFrag = surface.fragment;
		eyeDepth = surface.position.eye.z;
	}


	// "transparency"
	if ( payload.hit && surface.material.albedo.a < 0.999 ) {
		const float4 TRANSPARENCY_COLOR = float4(1.0 - surface.material.albedo.a);
		
		if ( surface.material.albedo.a < 0.001 ) outFrag = float4(0);

		RayTracePayload surfacePayload = payload;
		Ray transparency;
		transparency.direction = ray.direction;
		transparency.origin = surface.position.world;
		fogRay = transparency;

		trace( transparency, ubo.settings.rt.alphaTestOffset );
		if ( payload.hit ) {
			populateSurface( payload );
			directLighting();
		} else if (  0 <= ubo.settings.lighting.indexSkybox && ubo.settings.lighting.indexSkybox < CUBEMAPS ) {
			surface.fragment = samplerCubemaps[ubo.settings.lighting.indexSkybox].SampleLevel( ray.direction, 0 );
			surface.fragment.a = 4096;
			surface.position.eye.z /= 8;
		}
	#if FOG
		fog( transparency, surface.fragment.rgb, surface.fragment.a );
	#endif
		outFrag += TRANSPARENCY_COLOR * surface.fragment;
		eyeDepth = surface.position.eye.z;

		payload = surfacePayload;
		populateSurface( payload );
	}
#if FOG
	{
	//	surface.position.eye.z = eyeDepth;
	//	fog( fogRay, outFrag.rgb, outFrag.a );
	//	fog( ray, surface.fragment.rgb, surface.fragment.a );
	}
#endif

	// reflection
	if ( payload.hit ) {
		const float REFLECTIVITY = 1.0 - surface.material.roughness;
		const float4 REFLECTED_ALBEDO = surface.material.albedo * REFLECTIVITY;

		if ( REFLECTIVITY > 0.001 ) {
			RayTracePayload surfacePayload = payload;

			Ray reflection;
			reflection.origin = surface.position.world;
			reflection.direction = reflect( ray.direction, surface.normal.world );

			trace( reflection );

			if ( payload.hit ) {
				populateSurface( payload );
				directLighting();
			} else if (  0 <= ubo.settings.lighting.indexSkybox && ubo.settings.lighting.indexSkybox < CUBEMAPS ) {
				surface.fragment = samplerCubemaps[ubo.settings.lighting.indexSkybox].SampleLevel( reflection.direction, 0 );
				surface.fragment.a = 4096;
			}
		#if FOG
			fog( reflection, surface.fragment.rgb, surface.fragment.a );
		#endif
			outFrag += REFLECTED_ALBEDO * surface.fragment;

			payload = surfacePayload;
			populateSurface( payload );
		}
	}

	return outFrag;
}

[shader("raygeneration")]
void main() {
	const uint3 launchID = DispatchRaysIndex();
	const uint3 launchSize = DispatchRaysDimensions();

//	if ( ubo.settings.mode.frameNumber > 16 ) return;	
//	prngSeed = tea(launchID.y * launchSize.x + launchID.x, ubo.settings.mode.frameNumber);
	prngSeed = tea(launchID.y * launchSize.x + launchID.x, int(clock2x32ARB().x));
	surface.pass = PushConstant.pass;
	surface.subID = 0;
	surface.fragment = float4(0);
	surface.light = float4(0);
	surface.motion = float2(0);
	surface.material.indirect = float4(0);
	
	float4 outFrag = float4(0);

	const uint SAMPLES = min(ubo.settings.rt.samples, 4);
	const uint NUM_PATHS = min(ubo.settings.rt.paths, 8);
#if 1
	const uint FRAME_ACCUMULATION_VALUE = ubo.settings.rt.frameAccumulationMinimum > 0 ? min(ubo.settings.rt.frameAccumulationMinimum, ubo.settings.mode.frameNumber + 1) : ubo.settings.mode.frameNumber + 1;
#else
	const uint FRAME_ACCUMULATION_VALUE = min(32, ubo.settings.mode.frameNumber + 1);
#endif
	const float BLEND_FACTOR = 1.0f / float(FRAME_ACCUMULATION_VALUE);
	uint FRAME_NUMBER = ubo.settings.mode.frameNumber;

#if 0
	for ( uint samp = 0; samp < SAMPLES; ++samp, ++FRAME_NUMBER ) {
		{
			float2 center = float2(0.5);
			if ( FRAME_NUMBER > 0 ) center = float2( rnd(), rnd() );
			const float2 inUv = (float2(launchID.xy) + center) / float2(launchSize.xy);
		#if 1
			float4 target	= mul(ubo.eyes[surface.pass].iProjection, float4(inUv.x * 2.0f - 1.0f, inUv.y * 2.0f - 1.0f, 1, 1));
			float4 direction = mul(ubo.eyes[surface.pass].iView, float4(normalize(target.xyz), 0));

			surface.ray.direction = direction.xyz;
			surface.ray.origin = ubo.eyes[surface.pass].eyePos.xyz;
		#else
			const float4x4 iProjectionView = inverse( mul(ubo.eyes[surface.pass].projection, toMat4((float3x3) ubo.eyes[surface.pass].view)) );
			const float4 near4 = mul(iProjectionView, float4(2.0 * inUv - 1.0, -1.0, 1.0));
			const float4 far4 = mul(iProjectionView, float4(2.0 * inUv - 1.0, 1.0, 1.0));
			const float3 near3 = near4.xyz / near4.w;
			const float3 far3 = far4.xyz / far4.w;

			surface.ray.direction = normalize( far3 - near3 );
			surface.ray.origin = ubo.eyes[surface.pass].eyePos.xyz;
		#endif
		}

		{
			float4 curValue = float4(0);
			float4 curWeight = float4(1);
			for ( uint path = 0; path < NUM_PATHS; ++path ) {
				float4 stepValue = traceStep( surface.ray );
				curValue += stepValue * curWeight;

				if ( !payload.hit ) break;

				surface.ray.origin = surface.position.world;
				surface.ray.direction = samplingHemisphere( prngSeed, surface.normal.world );
				curWeight *= surface.material.albedo * dot( surface.ray.direction, surface.normal.world );
				
				if ( length(curWeight) < 0.01 ) break;
			}
			outFrag += curValue;
		}
	}
	{
		outFrag /= SAMPLES;
	}
#elif 0
	{
		float2 center = float2(0.5);
			if ( FRAME_NUMBER > 0 ) center = float2( rnd(), rnd() );
		const float2 inUv = (float2(launchID.xy) + center) / float2(launchSize.xy);
	#if 0
		float4 target	= mul(ubo.eyes[surface.pass].iProjection, float4(inUv.x * 2.0f - 1.0f, inUv.y * 2.0f - 1.0f, 1, 1));
		float4 direction = mul(ubo.eyes[surface.pass].iView, float4(normalize(target.xyz), 0));

		surface.ray.direction = direction.xyz;
		surface.ray.origin = ubo.eyes[surface.pass].eyePos.xyz;
	#else
		const float4x4 iProjectionView = inverse( mul(ubo.eyes[surface.pass].projection, toMat4((float3x3) ubo.eyes[surface.pass].view)) );
		const float4 near4 = mul(iProjectionView, float4(2.0 * inUv - 1.0, -1.0, 1.0));
		const float4 far4 = mul(iProjectionView, float4(2.0 * inUv - 1.0, 1.0, 1.0));
		const float3 near3 = near4.xyz / near4.w;
		const float3 far3 = far4.xyz / far4.w;

		surface.ray.direction = normalize( far3 - near3 );
		surface.ray.origin = ubo.eyes[surface.pass].eyePos.xyz;
	#endif
	}

	{
		float4 curValue = float4(0);
		float4 curWeight = float4(1);
		for ( uint path = 0; path < NUM_PATHS; ++path ) {
			float4 stepValue = traceStep( surface.ray );
			curValue += stepValue * curWeight;

			if ( !payload.hit ) break;

			surface.ray.origin = surface.position.world;
			surface.ray.direction = samplingHemisphere( prngSeed, surface.normal.world );
			curWeight *= surface.material.albedo * dot( surface.ray.direction, surface.normal.world );
			
			if ( length(curWeight) < 0.01 ) break;
		}
		outFrag += curValue;
	}
	{
		surface.fragment = outFrag;
	}
#else
	{
		float2 center = float2(0.5);
			if ( FRAME_NUMBER > 0 ) center = float2( rnd(), rnd() );
		const float2 inUv = (float2(launchID.xy) + center) / float2(launchSize.xy);
	#if 0
		float4 target	= mul(ubo.eyes[surface.pass].iProjection, float4(inUv.x * 2.0f - 1.0f, inUv.y * 2.0f - 1.0f, 1, 1));
		float4 direction = mul(ubo.eyes[surface.pass].iView, float4(normalize(target.xyz), 0));

		surface.ray.direction = direction.xyz;
		surface.ray.origin = ubo.eyes[surface.pass].eyePos.xyz;
	#else
		const float4x4 iProjectionView = inverse( mul(ubo.eyes[surface.pass].projection, toMat4((float3x3) ubo.eyes[surface.pass].view)) );
		const float4 near4 = mul(iProjectionView, float4(2.0 * inUv - 1.0, -1.0, 1.0));
		const float4 far4 = mul(iProjectionView, float4(2.0 * inUv - 1.0, 1.0, 1.0));
		const float3 near3 = near4.xyz / near4.w;
		const float3 far3 = far4.xyz / far4.w;

		surface.ray.direction = normalize( far3 - near3 );
		surface.ray.origin = ubo.eyes[surface.pass].eyePos.xyz;
	#endif
	}
	{
		surface.fragment = traceStep( surface.ray );
	}
#endif
	{
	#if BLOOM
		float brightness = luma(surface.fragment.rgb);
		float4 outFragBright = brightness > ubo.threshold ? float4(surface.fragment.rgb, 1.0) : float4(0, 0, 0, 1);
	//	imageStore(outImage, int2(launchID.xy), outFragBright);
	#endif
	#if FOG
		fog( surface.ray, surface.fragment.rgb, surface.fragment.a );
	#endif
	}

	{
		outFrag = surface.fragment;
		outFrag.a = 1;
	}

	if ( ubo.settings.mode.frameNumber == 0 ) {
		outImage[int2(launchID.xy)] = outFrag;
	} else {
	//	if ( length(outFrag.rgb) < 0.01f ) return;
		float4 blended = lerp(outImage[int2(launchID.xy)], outFrag, BLEND_FACTOR);

		outImage[int2(launchID.xy)] = blended;
	}
}