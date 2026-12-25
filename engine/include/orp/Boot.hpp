#pragma once
#include "orp/Config.hpp"
#include <string>

namespace orp {

void syncEntryForSnapshot(const Config& cfg, int id, const std::string& description = "");
void deleteEntryForSnapshot(const Config& cfg, int id);
int syncAllBootEntries(const Config& cfg);
void writeSnapshotsCfg(const Config& cfg);
void refreshBootMenu(const Config& cfg);
void regenerateGrubConfig();
std::string rollbackBoot(const Config& cfg, int id);
std::string rollbackMerge(Config& cfg, int id);

}
