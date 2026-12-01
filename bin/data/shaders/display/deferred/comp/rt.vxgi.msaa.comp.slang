#define RT 1
#define VXGI 1
#define MULTISAMPLING 1
#include "./comp.slangh"

[shader("compute")]
[numthreads(16, 16, 1)]
void main( uint3 dispatchThreadID : SV_DispatchThreadID ) {
	globalInvocationID = dispatchThreadID;
	if ( giPass( dispatchThreadID ) ) return; // (the passes that make the radiance of the world's grid are this shader told so by its push constant)

	resolveSurfaceFragment(); // (every sample of the pixel, as the other MSAA variants do: this was the single sample path with the multisampled attachments, which reads no sample)

	postProcess();
}
