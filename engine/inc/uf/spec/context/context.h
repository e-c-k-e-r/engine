#pragma once

// selects the rendering context back end
// spec/ siblings are byte for byte the same and GCC skips the second under #pragma once when mtimes match

#include <uf/config.h>
#include <uf/spec/universal.h>

// include universal
#include "universal.h"
// defines which implementation to use
#include UF_ENV_HEADER
//
