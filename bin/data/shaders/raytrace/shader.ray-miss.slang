#define RT 1
#define COMPUTE 1

#include "../common/macros.slangh"
#include "../common/structs.slangh"

[shader("miss")]
void main( inout RayTracePayload payload ) {
    payload.hit = false;
}
