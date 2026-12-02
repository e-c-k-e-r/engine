#define RT 0
#define MULTISAMPLING 1
#define GI 1
#include "./comp.slangh"

[shader("compute")]
[numthreads(16, 16, 1)]
void main( uint3 dispatchThreadID : SV_DispatchThreadID ) {
	globalInvocationID = dispatchThreadID;
	giDynBegin();

	resolveSurfaceFragment();

	postProcess();
}
