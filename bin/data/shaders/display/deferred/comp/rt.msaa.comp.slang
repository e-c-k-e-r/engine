#define RT 1
#define MULTISAMPLING 1
#define GI 0
#include "./comp.slangh"

[shader("compute")]
[numthreads(16, 16, 1)]
void main( uint3 dispatchThreadID : SV_DispatchThreadID ) {
	globalInvocationID = dispatchThreadID;
	giDynBegin(); // (what moves, as the passes of the GI left it: they are a shader of their own, see display/gi/comp.slang)

	resolveSurfaceFragment(); // (every sample of the pixel, as the other MSAA variants do: this was the single sample path with the multisampled attachments, which reads no sample)

	postProcess();
}
