#pragma once

#include <uf/config.h>
// In the event some fool includes this file directly
#include "universal.h"
// Windows-specific stuffs
#ifdef UF_ENV_WINDOWS

// Headers
#include <windows.h>

// these macros interfere with other things, `near` and `far` are no longer usable names
#ifdef near
	#undef near
#endif
#ifdef far
	#undef far
#endif
// (winuser.h's, for DrawStateA/W: uf::renderer::DrawState is a type)
#ifdef DrawState
	#undef DrawState
#endif

#endif