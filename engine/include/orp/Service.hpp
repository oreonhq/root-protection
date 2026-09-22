#pragma once
#include "orp/Config.hpp"
#include <string>

namespace orp {

std::string enableProtection(Config& cfg);
std::string disableProtection(Config& cfg);
std::string statusText(const Config& cfg);

}
