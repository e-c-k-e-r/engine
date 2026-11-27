[[vk::binding(0, 0)]] SamplerCube environmentMap;
[[vk::binding(1, 0)]] [[vk::image_format("rgba16f")]] RWTexture2DArray<float4> irradianceMap;

static const float PI = 3.14159265359;

float3 getDirection(uint face, float2 uv) {
	float3 dir = float3(0);
	uv = uv * 2.0 - 1.0;
	switch(face) {
		case 0: dir = float3( 1.0, -uv.y, -uv.x); break; // POSITIVE_X
		case 1: dir = float3(-1.0, -uv.y,  uv.x); break; // NEGATIVE_X
		case 2: dir = float3( uv.x,  1.0,  uv.y); break; // POSITIVE_Y
		case 3: dir = float3( uv.x, -1.0, -uv.y); break; // NEGATIVE_Y
		case 4: dir = float3( uv.x, -uv.y,  1.0); break; // POSITIVE_Z
		case 5: dir = float3(-uv.x, -uv.y, -1.0); break; // NEGATIVE_Z
	}
	return normalize(dir);
}

[shader("compute")]
[numthreads(16, 16, 1)]
void main( uint3 dispatchThreadID : SV_DispatchThreadID ) {
	int3 storePos = int3(dispatchThreadID);
	uint irradianceWidth, irradianceHeight, irradianceLayers;
	irradianceMap.GetDimensions(irradianceWidth, irradianceHeight, irradianceLayers);
	int2 size = int2(irradianceWidth, irradianceHeight);
	if (storePos.x >= size.x || storePos.y >= size.y) return;

	float2 uv = (float2(storePos.xy) + 0.5) / float2(size);
	float3 normal = getDirection(storePos.z, uv);

	float3 irradiance = float3(0.0);
	float3 up	= float3(0.0, 1.0, 0.0);
	float3 right = normalize(cross(up, normal));
	up		 = normalize(cross(normal, right));

	float sampleDelta = 0.025;
	float nrSamples = 0.0;

	for(float phi = 0.0; phi < 2.0 * PI; phi += sampleDelta) {
		for(float theta = 0.0; theta < 0.5 * PI; theta += sampleDelta) {
			float3 tangentSample = float3(sin(theta) * cos(phi),  sin(theta) * sin(phi), cos(theta));
			float3 sampleVec = tangentSample.x * right + tangentSample.y * up + tangentSample.z * normal;

			irradiance += environmentMap.SampleLevel(sampleVec, 0).rgb * cos(theta) * sin(theta);
			nrSamples++;
		}
	}
	irradiance = PI * irradiance * (1.0 / float(nrSamples));

	irradianceMap[storePos] = float4(irradiance, 1.0);
}
