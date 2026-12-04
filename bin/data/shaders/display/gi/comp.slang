#define RT 0
#define MULTISAMPLING 0
#define GI 1
#include "../deferred/comp/comp.slangh"

// The passes that make the radiance of the world's grid, the probes and the cascades (giPass, common/giradiance.slangh): a shader of their own, dispatched for each by DeferredRenderMode::createCommandBuffers, told which by its
// push constant. It has what the shading shader declares (the same header), so it is bound as it is, and it is not the shading shader with every pass in it: what is not reached from here is not in the module, which a driver
// compiles for each pipeline
[shader("compute")]
[numthreads(16, 16, 1)]
void main( uint3 dispatchThreadID : SV_DispatchThreadID ) {
	globalInvocationID = dispatchThreadID;
#if !MULTISAMPLING
	if ( PushConstant.aux == 22u ) { giLightMaskPass( dispatchThreadID.x + dispatchThreadID.y * GI_PASS_WIDTH ); return; }
	if ( PushConstant.aux == 23u ) { giLightMaskDone( dispatchThreadID.x + dispatchThreadID.y * GI_PASS_WIDTH ); return; } // (22: the masks of which lights can be seen from the voxels, before they are lit)
	if ( PushConstant.aux == 21u ) { giScreenPass( dispatchThreadID.xy ); return; } // (21: not one of the passes of giPass, which is told by `aux` too)
#endif
	giPass( dispatchThreadID );
}
