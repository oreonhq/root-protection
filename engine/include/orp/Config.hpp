#pragma once
#include "orp/Types.hpp"
#include <string>
#include <vector>

namespace orp {

constexpr const char* kDefaultConfigPath = "/etc/root-protection/config.toml";
constexpr const char* kStateDir = "/var/lib/root-protection";
constexpr const char* kDefaultSnapDir = "/var/lib/root-protection/snaps";
constexpr const char* kDefaultBackupDir = "/var/lib/root-protection/backups";

struct Config {
  bool enabled = false;
  std::string snapshot_dir = kDefaultSnapDir;
  std::string backup_dir = kDefaultBackupDir;
  bool boot_sync = true;
  bool boot_snapshot = false;

  RetentionPolicy retention;

  double warn_data_percent = 70;
  double crit_data_percent = 85;
  bool refuse_create_on_crit = true;
  bool wall_on_crit = true;

  bool guard_enabled = true;
  bool guard_interactive_only = true;
  bool guard_require_confirm = true;
  bool guard_allow_force = true;
  std::string guard_log = "/var/log/root-protection/guard.log";
  std::vector<std::string> guard_protected_paths;

  bool dnf_pre_post = true;
  bool dnf_sync_boot = true;

  bool watch_enabled = false;
  std::vector<std::string> watch_paths = {"/boot", "/etc", "/usr/lib", "/usr/bin"};
  int watch_rate_limit_sec = 300;

  std::vector<std::string> excludes;

  static Config load(const std::string& path = kDefaultConfigPath);
  void save(const std::string& path = kDefaultConfigPath) const;
  std::string storePath() const;
  std::string backupPath() const;
};

std::vector<std::string> defaultExcludes();
std::vector<std::string> defaultProtectedPaths();

}
