// The physics unit tests (run them with the `test` console command, e.g. `test Physics`); they used to be #included into impl.cpp behind UF_PHYSICS_TEST
#include <uf/utils/math/physics/impl.h>
#include <uf/utils/math/physics/common.h>
#include <uf/utils/math/physics/narrowphase.h>
#include <uf/utils/math/physics/broadphase.h>
#include <uf/utils/math/physics/integration.h>
#include <uf/utils/math/physics/solvers.h>
#include <uf/utils/math/physics/constraints.h>

#include "tests.inl"
