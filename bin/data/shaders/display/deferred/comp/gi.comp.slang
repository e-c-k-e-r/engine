#define RT 0
#define MULTISAMPLING 0
#define GI 1
#define LIGHT_TILES 1
#include "./comp.slangh"

[shader("compute")]
[numthreads(16, 16, 1)]
void main( uint3 dispatchThreadID : SV_DispatchThreadID ) {
	globalInvocationID = dispatchThreadID;
	giDynBegin();

	populateSurface();
	tileLights();
	indirectLighting();
	directLighting();
	postProcess();
}
