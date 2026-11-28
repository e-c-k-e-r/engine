// The render mode list is cached against ext::vulkan::renderModeRevision, which every render mode bumps when it is made, copied or destroyed (`test Vulkan`)
#include <uf/utils/tests/tests.h>

#if UF_USE_VULKAN
#include <uf/ext/vulkan/rendermode.h>
#include <uf/ext/vulkan/vulkan.h>

TEST(Vulkan_RenderModeRevisionFollowsItsLifecycle, {
	const size_t start = ext::vulkan::renderModeRevision.load();
	size_t afterMake, afterCopy, afterDestroy;
	{
		ext::vulkan::RenderMode original;
		afterMake = ext::vulkan::renderModeRevision.load();
		EXPECT_GT( afterMake, start );
		{
			ext::vulkan::RenderMode copy( original ); // what a component is
			afterCopy = ext::vulkan::renderModeRevision.load();
			EXPECT_GT( afterCopy, afterMake );
		}
		afterDestroy = ext::vulkan::renderModeRevision.load();
		EXPECT_GT( afterDestroy, afterCopy );
	}
	EXPECT_GT( ext::vulkan::renderModeRevision.load(), afterDestroy );
})
#endif
