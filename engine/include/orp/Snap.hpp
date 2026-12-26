#pragma once
#include "orp/Config.hpp"
#include "orp/Types.hpp"
#include "orp/Util.hpp"
#include <optional>
#include <string>
#include <sys/types.h>
#include <vector>

namespace orp {

class SkipError : public Error {
public:
  using Error::Error;
};

class EngineLock {
public:
  explicit EngineLock(const std::string& store, int lock_timeout_sec = -1, pid_t watch_pid = 0);
  ~EngineLock();
  EngineLock(const EngineLock&) = delete;
  EngineLock& operator=(const EngineLock&) = delete;
private:
  int fd_ = -1;
};

std::string snapFs(const std::string& store, int id);
std::string snapInfoPath(const std::string& store, int id);
SnapshotInfo readInfo(const std::string& store, int id);
void writeInfo(const std::string& store, int id, const SnapshotInfo& info);
std::vector<int> listNumbers(const std::string& store);
int nextNumber(const std::string& store);

int createSnapshot(Config& cfg, const std::string& reason = "manual",
                   const std::string& description = "",
                   const std::string& type = "single",
                   int pre_number = 0,
                   bool important = false,
                   bool sync_boot = true,
                   int lock_timeout_sec = -1,
                   bool require_baseline = false,
                   pid_t watch_pid = 0);
void deleteSnapshot(Config& cfg, int id, bool sync_boot = true);
std::vector<SnapshotInfo> listSnapshots(const Config& cfg);
void pinSnapshot(Config& cfg, int id, bool pinned);
void restoreTree(const Config& cfg, int id, const std::string& target = "/");
std::vector<int> pruneSnapshots(Config& cfg);
bool verifySnapshot(const Config& cfg, int id, std::string* detail = nullptr);
std::string fileLevelRestore(const Config& cfg, int id,
                             const std::vector<std::string>& paths,
                             const std::string& target = "/");

}
