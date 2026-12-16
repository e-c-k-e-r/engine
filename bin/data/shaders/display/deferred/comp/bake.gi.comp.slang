#define RT 0
#define MULTISAMPLING 0
#define GI 1
#define BAKE 1
#include "./comp.slangh"

// a bake's tile of texels (common/bake.slangh), the rest of the world's light from the static field
[shader("compute")]
[numthreads(8, 8, 1)]
void main( uint3 dispatchThreadID : SV_DispatchThreadID ) {
	globalInvocationID = dispatchThreadID;
	bakeTexel( dispatchThreadID );
}
