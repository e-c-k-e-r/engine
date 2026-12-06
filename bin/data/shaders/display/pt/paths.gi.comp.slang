#define RT 1
#define PT_PATHS_PASS 1
#define MULTISAMPLING 0
#define GI 1
#include "../deferred/comp/comp.slangh"

// paths.comp with the GI code, for scenes with the grid; tail light read from its cascades
[shader("compute")]
[numthreads(16, 16, 1)]
void main( uint3 dispatchThreadID : SV_DispatchThreadID, uint local : SV_GroupIndex ) {
	ptPathsPass( dispatchThreadID.xy, local );
}
