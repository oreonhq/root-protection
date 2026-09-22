#pragma once
#include "orp/Config.hpp"
#include "orp/Types.hpp"
#include <string>
#include <vector>

namespace orp {

BackupInfo createBackup(const Config& cfg, const std::string& dest = "",
                        int from_snap = 0);
std::vector<BackupInfo> listBackups(const Config& cfg, const std::string& dest = "");
bool verifyBackup(const Config& cfg, const std::string& id, const std::string& dest = "");
void restoreBackup(const Config& cfg, const std::string& id,
                   const std::string& target, const std::string& dest = "");
void deleteBackup(const Config& cfg, const std::string& id, const std::string& dest = "");

}
