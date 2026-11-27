#define RT 0
#define VXGI 0
#define MULTISAMPLING 0
#include "./comp.slangh"

[shader("compute")]
[numthreads(16, 16, 1)]
void main( uint3 dispatchThreadID : SV_DispatchThreadID ) {
	globalInvocationID = dispatchThreadID;

	populateSurface();
	directLighting();
	postProcess();
}
