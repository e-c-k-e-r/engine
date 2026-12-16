#define RT 1
#define MULTISAMPLING 0
#define GI 0
#define BAKE 1
#include "./comp.slangh"

// a bake's tile of texels (common/bake.slangh)
[shader("compute")]
[numthreads(8, 8, 1)]
void main( uint3 dispatchThreadID : SV_DispatchThreadID ) {
	globalInvocationID = dispatchThreadID;
	bakeTexel( dispatchThreadID );
}
