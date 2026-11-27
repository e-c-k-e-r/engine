struct FragmentInput {
	[[vk::location(0)]] float2 inUv;
	[[vk::location(1)]] nointerpolation uint inPass;
};

struct FragmentOutput {
	float4 outLeft : SV_Target0;
	float4 outRight : SV_Target1;
};

[[vk::binding(1, 0)]] Sampler2DArray samplerColor;

[[vk::constant_id(0)]] const int FORCE_OPAQUE = 0;

#define TEXTURES 1

#include "../../common/macros.slangh"
#include "../../common/structs.slangh"
#include "../../common/functions.slangh"

[shader("fragment")]
FragmentOutput main( FragmentInput input ) {
	FragmentOutput output;
	output.outLeft = float4(0.0);
	output.outRight = float4(0.0);

	float4 outColor = samplerColor.Sample( float3(input.inUv, input.inPass) );
	if ( FORCE_OPAQUE == 1 ) outColor.a = 1;

	if ( input.inPass == 0 ) output.outLeft = outColor;
	else if ( input.inPass == 1 ) output.outRight = outColor;
	return output;
}
