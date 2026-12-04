#define COMPUTE 1

// The upsample of the bloom: the levels of the chain that the downsample made, each times its weight, added up from the coarsest to the finest, each level read through a tent filter where the one under it is added, and the sum
// (the level 0, the soft knee of the frame, is the frame's own) put on the frame. A level a dispatch (`PushConstant.aux` is the level, FINAL is the frame's), the level of the chain written where it was, as the level above it is read

[[vk::constant_id(0)]] const uint MIPS = 6;

struct PushBlock {
	uint pass;
	uint draw;
	uint aux;
};
[[vk::push_constant]] ConstantBuffer<PushBlock> PushConstant;

static const uint FINAL = 255;
static const uint DOWN = 128; // (the levels after the first are made here too, a level a step: DOWN + the level, from the one above it)

[[vk::binding(0, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> imageColor;
[[vk::binding(1, 0)]] Sampler2D samplerBloom;
[[vk::binding(3, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> outImage[MIPS];

struct UBO {
	float threshold;
	float smoothness;
	uint size;
	float padding1;

	float weights[32];
};
[[vk::binding(2, 0)]] ConstantBuffer<UBO> ubo;

// what the downsample made of a texel of the frame (the soft knee of its colour): the level 0 of the chain is this, and is not stored, as it is read at the centre of a texel of the frame
float3 softKnee(float3 color) {
	const float luminance = dot(color, float3(0.2126, 0.7152, 0.0722));
	float rq = clamp(luminance - ubo.threshold + ubo.smoothness, 0.0, 2.0 * ubo.smoothness);
	rq = (rq * rq) / (4.0 * ubo.smoothness + 0.0001);
	const float value = max(rq, luminance - ubo.threshold);
	return color * (value / (max(luminance, 0.0001)));
}

// a level of the chain at a point of the frame, through a tent filter of nine taps (1 2 1 / 2 4 2 / 1 2 1 of the level's texels about the point, each tap one the sampler makes between four): it is smooth where a single tap of a
// level that is a sixteenth of the frame is blocks. Not nearer the edge than half a texel of the level, which the sampler (that wraps) would take from the other side of the frame
float3 tent(float2 uv, uint level) {
	uint width, height, levels;
	samplerBloom.GetDimensions(int(level), width, height, levels);
	const float2 texel = 1.0 / float2(width, height);
	const float2 edge = 0.5 * texel;
	float3 sum = float3(0.0);
	[unroll] for ( int y = -1; y <= 1; ++y ) {
		[unroll] for ( int x = -1; x <= 1; ++x ) {
			sum += samplerBloom.SampleLevel(clamp(uv + float2(x, y) * texel, edge, 1.0 - edge), float(level)).rgb * float((2 - abs(x)) * (2 - abs(y)));
		}
	}
	return sum * (1.0 / 16.0);
}

// a point of the level above the one that is made, in the sampler's way: not nearer the edge than half a texel
float3 tapDown(float2 uv, uint level) {
	uint width, height, levels;
	samplerBloom.GetDimensions(int(level), width, height, levels);
	const float2 edge = 0.5 / float2(width, height);
	return samplerBloom.SampleLevel(clamp(uv, edge, 1.0 - edge), float(level)).rgb;
}

[shader("compute")]
[numthreads(16, 16, 1)]
void main( uint3 dispatchThreadID : SV_DispatchThreadID ) {
	const int2 texel = int2(dispatchThreadID.xy);
	const uint level = PushConstant.aux;
	const uint levels = min(MIPS, ubo.size);
	uint imageWidth, imageHeight;
	imageColor.GetDimensions(imageWidth, imageHeight);
	const int2 frame = int2(imageWidth, imageHeight);

	if ( level != FINAL && level >= DOWN ) {
		// a level after the first, from the one above it (the first is the SPD's, which takes the soft knee and the Karis average of the frame): the dual Kawase filter, the middle four times and the four corners of a texel of
		// the level above, each of the five a tap the sampler makes between four, which is a footprint of 4 x 4 of the texels with the weights of a tent where a box of 2 x 2 is aliased
		const uint made = level - DOWN;
		const int2 size = max(frame >> made, int2(1));
		if ( texel.x >= size.x || texel.y >= size.y || made < 2 || made >= levels ) return;
		uint width, height, mips;
		samplerBloom.GetDimensions(int(made - 1), width, height, mips);
		const float2 step = 1.0 / float2(width, height);
		const float2 uv = (float2(texel) + 0.5) / float2(size);
		float3 sum = tapDown(uv, made - 1) * 4.0;
		sum += tapDown(uv + float2(-step.x, -step.y), made - 1);
		sum += tapDown(uv + float2( step.x, -step.y), made - 1);
		sum += tapDown(uv + float2(-step.x,  step.y), made - 1);
		sum += tapDown(uv + float2( step.x,  step.y), made - 1);
		outImage[made][texel] = float4(sum * 0.125, 1.0);
		return;
	}

	if ( level != FINAL ) {
		// a level of the chain: its weight of it, and what the levels under it have made
		const int2 size = max(frame >> level, int2(1));
		if ( texel.x >= size.x || texel.y >= size.y || level == 0 || level >= levels ) return;
		float3 sum = outImage[level][texel].rgb * ubo.weights[level];
		if ( level + 1 < levels ) sum += tent((float2(texel) + 0.5) / float2(size), level + 1);
		outImage[level][texel] = float4(sum, 1.0);
		return;
	}

	if ( texel.x >= frame.x || texel.y >= frame.y ) return;
	const float2 uv = (float2(texel) + 0.5) / float2(frame);
	const float3 base = imageColor[texel].rgb;
	float3 bloom = softKnee(base) * ubo.weights[0];
	float weightSum = ubo.weights[0];
	for ( uint i = 1; i < levels; ++i ) weightSum += ubo.weights[i];
	if ( levels > 1 ) bloom += tent(uv, 1);
	if ( weightSum > 0.0 ) bloom /= weightSum;
	imageColor[texel] = float4(base + bloom, 1.0);
}
