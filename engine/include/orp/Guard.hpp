#pragma once
#include "orp/Config.hpp"
#include <string>
#include <vector>

namespace orp {

struct GuardVerdict {
  bool blocked = false;
  std::string path;
  std::string reason;
};

GuardVerdict guardEvaluate(const Config& cfg, const std::string& cmd,
                           const std::vector<std::string>& args,
                           const std::string& cwd);

int guardCheck(const Config& cfg, const std::string& cmd,
               const std::vector<std::string>& args);

int guardOff(const std::string& duration);
int guardOn();
bool guardBypassActive(long* remaining_sec = nullptr);

std::string guardStatusText(const Config& cfg);

}
