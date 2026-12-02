#define RT 0
#define MULTISAMPLING 0
#define GI 1
#include "../deferred/comp/comp.slangh"

// passes that make the grid, probes and cascades (giPass), push constant says which
[shader("compute")]
[numthreads(16, 16, 1)]
void main( uint3 dispatchThreadID : SV_DispatchThreadID ) {
	globalInvocationID = dispatchThreadID;
	giPass( dispatchThreadID );
}
