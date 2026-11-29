#define RT 1
#define VXGI 0
#define MULTISAMPLING 1
#include "./comp.slangh"

[shader("compute")]
[numthreads(16, 16, 1)]
void main( uint3 dispatchThreadID : SV_DispatchThreadID ) {
	globalInvocationID = dispatchThreadID;

	resolveSurfaceFragment(); // (every sample of the pixel, as the other MSAA variants do: this was the single sample path with the multisampled attachments, which reads no sample)

	postProcess();
}
