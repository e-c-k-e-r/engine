[[vk::binding(0, 0)]] Sampler2D samplerA;
[[vk::binding(1, 0)]] Sampler2D samplerB;
[[vk::binding(2, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> imageOutput;

[shader("compute")]
[numthreads(16, 16, 1)]
void main( uint3 dispatchThreadID : SV_DispatchThreadID ) {
    int2 texCoords = int2(dispatchThreadID.xy);
    uint imageWidth, imageHeight;
    imageOutput.GetDimensions(imageWidth, imageHeight);
    int2 size = int2(imageWidth, imageHeight);

    if(texCoords.x >= size.x || texCoords.y >= size.y) return;

    float2 uv = (float2(texCoords) + float2(0.5)) / float2(size);

    float4 colorA = samplerA.SampleLevel(uv, 0);
    float4 colorB = samplerB.SampleLevel(uv, 0);

    float4 finalColor = float4(lerp(colorA.rgb, colorB.rgb, colorB.a), 1.0);

    imageOutput[texCoords] = finalColor;
}
