[[vk::binding(0, 0)]] Sampler2D samplerColor;

struct UBO {
	float curTime;
	float gamma;
	float exposure;
	uint padding;
};
[[vk::binding(1, 0)]] ConstantBuffer<UBO> ubo;

[[vk::constant_id(0)]] const int FORCE_OPAQUE = 0;

#define TONE_MAP 1
#define GAMMA_CORRECT 1
#define TEXTURES 1

#include "../../common/macros.slangh"
#include "../../common/structs.slangh"
#include "../../common/functions.slangh"

struct FragmentInput {
	[[vk::location(0)]] float2 inUv;
	[[vk::location(1)]] nointerpolation uint inPass;
};

[shader("fragment")]
float4 main( FragmentInput input ) : SV_Target0 {
	float4 outColor = samplerColor.Sample( input.inUv );
	if ( FORCE_OPAQUE == 1 ) outColor.a = 1;
#if TONE_MAP
	toneMap(outColor, ubo.exposure);
#endif
#if GAMMA_CORRECT
	gammaCorrect(outColor, ubo.gamma);
#endif
	return outColor;
}
