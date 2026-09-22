#pragma once
#include "orp/Config.hpp"
#include "orp/Types.hpp"

namespace orp {

DiskHealth checkHealth(const Config& cfg);
void assertCanCreate(const Config& cfg);

}
