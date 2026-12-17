struct FragmentInput {
	[[vk::location(0)]] float4 inColor;
};

[shader("fragment")]
float4 main( FragmentInput input ) : SV_Target0 {
	float4 outColor;
	// needs to be specified like this for some unknown reason
	outColor.rgb = input.inColor.rgb;
	outColor.a = input.inColor.a;
	return outColor;
}
