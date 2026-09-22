#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace orp {

enum class SnapReason {
  Manual, Timer, Dnf, PreUpgrade, Guard, Unknown
};

inline const char* reasonToString(SnapReason r) {
  switch (r) {
    case SnapReason::Manual: return "manual";
    case SnapReason::Timer: return "timer";
    case SnapReason::Dnf: return "dnf";
    case SnapReason::PreUpgrade: return "pre-upgrade";
    case SnapReason::Guard: return "guard";
    default: return "unknown";
  }
}

inline SnapReason reasonFromString(const std::string& s) {
  if (s == "manual") return SnapReason::Manual;
  if (s == "timer") return SnapReason::Timer;
  if (s == "dnf") return SnapReason::Dnf;
  if (s == "pre-upgrade") return SnapReason::PreUpgrade;
  if (s == "guard") return SnapReason::Guard;
  return SnapReason::Unknown;
}

struct SnapshotInfo {
  int id = 0;
  std::string time;
  std::string reason = "manual";
  std::string description;
  std::string type = "single";
  std::string cleanup = "number";
  std::string user;
  std::string hostname;
  std::string kernel;
  std::string fs_type;
  std::string engine = "hardlink";
  int64_t size_unique = 0;
  int64_t size_logical = 0;
  bool pinned = false;
  bool important = false;
  int changed = -1;
  int pre = 0;
  std::string path;
};

struct BackupInfo {
  std::string id;
  std::string time;
  std::string dest;
  std::string method;
  int64_t size = 0;
  std::string checksum;
  bool verified = false;
};

struct DiskHealth {
  double used_percent = 0;
  int64_t total = 0;
  int64_t free = 0;
  std::string level = "ok";
  std::string message;
};

struct RootLayout {
  std::string fstype;
  std::string source;
  std::string boot_source;
  bool rsync = false;
  bool overlay = false;
  bool btrfs = false;
  std::vector<std::string> issues;
  std::vector<std::string> warnings;
  bool ok() const { return issues.empty(); }
};

struct RetentionPolicy {
  int number_limit = 10;
  int number_limit_important = 5;
  int daily = 7;
  int weekly = 2;
  int monthly = 1;
  int dnf_limit = 8;
  bool empty_pre_post_cleanup = true;
};

}
