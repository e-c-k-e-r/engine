#define RT 1
#define COMPUTE 1

[[vk::constant_id(0)]] const uint PASSES = 2;
[[vk::constant_id(1)]] const uint TEXTURES = 512;
[[vk::constant_id(2)]] const uint CUBEMAPS = 128;

#include "../common/macros.slangh"
#include "../common/structs.slangh"

[shader("closesthit")]
void main( inout RayTracePayload payload, in BuiltInTriangleIntersectionAttributes attribs ) {
	payload.hit = true;
	payload.instanceID = InstanceID();
	payload.primitiveID = PrimitiveIndex();
	payload.attributes = attribs.barycentrics;
}
