#define RT 1
#define VXGI 0
#define MULTISAMPLING 0
#include "./comp.slangh"

[shader("compute")]
[numthreads(16, 16, 1)]
void main( uint3 dispatchThreadID : SV_DispatchThreadID ) {
	globalInvocationID = dispatchThreadID;
	if ( giPass( dispatchThreadID ) ) return; // (the passes that make the radiance of the world's grid are this shader told so by its push constant)

	populateSurface();
	indirectLighting();
	directLighting();
	postProcess();
}
