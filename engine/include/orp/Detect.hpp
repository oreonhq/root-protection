#pragma once
#include "orp/Types.hpp"
#include <string>

namespace orp {

RootLayout detectLayout();
std::string doctorText(const RootLayout* layout = nullptr);

}
