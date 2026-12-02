#define RT 1
#define MULTISAMPLING 0
#define GI 0
#include "./comp.slangh"

[shader("compute")]
[numthreads(16, 16, 1)]
void main( uint3 dispatchThreadID : SV_DispatchThreadID ) {
	globalInvocationID = dispatchThreadID;
	giDynBegin();

	populateSurface();
	indirectLighting();
	directLighting();
	postProcess();
}
