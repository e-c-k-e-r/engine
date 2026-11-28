#pragma once

// Selects the rendering context back end for this platform. (This file and its siblings in spec/ are otherwise byte for byte the same, which makes
// GCC take them for one file under #pragma once when their modification times match: the second one included was silently skipped, and spec::controller was undeclared.)

#include <uf/config.h>
#include <uf/spec/universal.h>

// include universal
#include "universal.h"
// defines which implementation to use
#include UF_ENV_HEADER
//
