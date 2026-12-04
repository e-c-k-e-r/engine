#define RT 0
#define MULTISAMPLING 0
#define GI 1
#include "../deferred/comp/comp.slangh"

// passes that make the grid, probes and cascades (giPass), push constant says which
[shader("compute")]
[numthreads(16, 16, 1)]
void main( uint3 dispatchThreadID : SV_DispatchThreadID ) {
	globalInvocationID = dispatchThreadID;
#if !MULTISAMPLING
	if ( PushConstant.aux == 22u ) { giLightMaskPass( dispatchThreadID.x + dispatchThreadID.y * GI_PASS_WIDTH ); return; }
	if ( PushConstant.aux == 23u ) { giLightMaskDone( dispatchThreadID.x + dispatchThreadID.y * GI_PASS_WIDTH ); return; }
	if ( PushConstant.aux == 21u ) { giScreenPass( dispatchThreadID.xy ); return; }
#endif
	giPass( dispatchThreadID );
}
