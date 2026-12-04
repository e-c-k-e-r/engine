#define RT 0
#define MULTISAMPLING 0
#define GI 0
#define LIGHT_TILES 1 // (the lights are found for the tile of the thread: see common/lighttiles.slangh)
#include "./comp.slangh"

[shader("compute")]
[numthreads(16, 16, 1)]
void main( uint3 dispatchThreadID : SV_DispatchThreadID ) {
	globalInvocationID = dispatchThreadID;
	giDynBegin(); // (what moves, as the passes of the GI left it: they are a shader of their own, see display/gi/comp.slang)

	populateSurface();
	tileLights(); // (the lights of the tile: every thread of the workgroup comes here)
	indirectLighting();
	directLighting();
	postProcess();
}
