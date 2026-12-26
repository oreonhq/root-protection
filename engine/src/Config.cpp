#include "orp/Config.hpp"
#include "orp/Util.hpp"
#include <fstream>
#include <sstream>
#include <algorithm>

namespace orp {

std::vector<std::string> defaultExcludes() {
  return {
    "/dev/*", "/proc/*", "/sys/*", "/run/*", "/tmp/*",
    "/mnt/*", "/media/*", "/lost+found",
    "/swapfile",
    "/var/tmp/*", "/var/cache/*",
    "/var/log/journal/*",
    "/var/lib/libvirt/images/*",
    "/var/lib/containers/*",
    "/var/lib/docker/*",
    "/var/lib/root-protection/snaps",
    "/var/lib/root-protection/snaps/**",
    "/var/lib/root-protection/backups",
    "/var/lib/root-protection/backups/**",
    "/home/*/.cache", "/home/*/.cache/**",
    "/home/*/.local/share/Trash", "/home/*/.local/share/Trash/**",
    "/root/.cache", "/root/.cache/**",
  };
}

std::vector<std::string> defaultProtectedPaths() {
  return {
    "/",
    "/bin", "/boot", "/boot/efi", "/etc", "/home", "/lib", "/lib64",
    "/opt", "/root", "/sbin", "/srv", "/usr", "/var",
    "/usr/bin", "/usr/sbin", "/usr/lib", "/usr/lib64", "/usr/libexec", "/usr/share",
    "/dev", "/proc", "/run", "/sys",
  };
}

static std::string unquote(std::string v) {
  v = trim(v);
  if (v.size() >= 2 && ((v.front() == '"' && v.back() == '"') || (v.front() == '\'' && v.back() == '\'')))
    return v.substr(1, v.size() - 2);
  return v;
}

static bool parseBool(const std::string& v) {
  auto s = unquote(v);
  return s == "true" || s == "1" || s == "yes";
}

Config Config::load(const std::string& path) {
  Config c;
  c.excludes = defaultExcludes();
  c.guard_protected_paths = defaultProtectedPaths();
  if (!pathExists(path)) return c;
  std::ifstream f(path);
  if (!f) return c;
  std::string section;
  std::string line;
  while (std::getline(f, line)) {
    line = trim(line);
    if (line.empty() || line[0] == '#') continue;
    if (line.front() == '[' && line.back() == ']') {
      section = line.substr(1, line.size() - 2);
      continue;
    }
    auto eq = line.find('=');
    if (eq == std::string::npos) continue;
    std::string key = trim(line.substr(0, eq));
    std::string val = trim(line.substr(eq + 1));
    if (!val.empty() && val.front() != '"' && val.front() != '\'' && val.front() != '[') {
      auto hash = val.find('#');
      if (hash != std::string::npos) val = trim(val.substr(0, hash));
    }
    if (section == "general") {
      if (key == "enabled") c.enabled = parseBool(val);
      else if (key == "snapshot_dir") c.snapshot_dir = unquote(val);
      else if (key == "backup_dir") c.backup_dir = unquote(val);
      else if (key == "boot_sync") c.boot_sync = parseBool(val);
      else if (key == "boot_snapshot") c.boot_snapshot = parseBool(val);
    } else if (section == "retention") {
      if (key == "number_limit") c.retention.number_limit = std::stoi(unquote(val));
      else if (key == "number_limit_important") c.retention.number_limit_important = std::stoi(unquote(val));
      else if (key == "timeline_limit_daily" || key == "daily") c.retention.daily = std::stoi(unquote(val));
      else if (key == "timeline_limit_weekly" || key == "weekly") c.retention.weekly = std::stoi(unquote(val));
      else if (key == "timeline_limit_monthly" || key == "monthly") c.retention.monthly = std::stoi(unquote(val));
      else if (key == "dnf_limit") c.retention.dnf_limit = std::stoi(unquote(val));
      else if (key == "empty_pre_post_cleanup") c.retention.empty_pre_post_cleanup = parseBool(val);
    } else if (section == "health") {
      if (key == "warn_data_percent") c.warn_data_percent = std::stod(unquote(val));
      else if (key == "crit_data_percent") c.crit_data_percent = std::stod(unquote(val));
      else if (key == "refuse_create_on_crit") c.refuse_create_on_crit = parseBool(val);
      else if (key == "wall_on_crit") c.wall_on_crit = parseBool(val);
    } else if (section == "guard") {
      if (key == "enabled") c.guard_enabled = parseBool(val);
      else if (key == "interactive_only") c.guard_interactive_only = parseBool(val);
      else if (key == "require_confirm") c.guard_require_confirm = parseBool(val);
      else if (key == "allow_force_env") c.guard_allow_force = parseBool(val);
      else if (key == "log_path") c.guard_log = unquote(val);
      else if (key == "protected_paths") {
        std::string body = unquote(val);
        if (!body.empty() && body.front() == '[') {
          c.guard_protected_paths.clear();
          std::string cur;
          for (char ch : body) {
            if (ch == '"' || ch == '\'') continue;
            if (ch == ',' || ch == '[' || ch == ']') {
              cur = trim(cur);
              if (!cur.empty()) c.guard_protected_paths.push_back(cur);
              cur.clear();
            } else cur.push_back(ch);
          }
          cur = trim(cur);
          if (!cur.empty()) c.guard_protected_paths.push_back(cur);
        }
      }
    } else if (section == "dnf") {
      if (key == "pre_post_snapshots") c.dnf_pre_post = parseBool(val);
      else if (key == "sync_boot_after") c.dnf_sync_boot = parseBool(val);
    } else if (section == "watch") {
      if (key == "enabled") c.watch_enabled = parseBool(val);
      else if (key == "rate_limit_sec") c.watch_rate_limit_sec = std::stoi(unquote(val));
      else if (key == "paths") {
        std::string body = unquote(val);
        if (!body.empty() && body.front() == '[') {
          c.watch_paths.clear();
          std::string cur;
          for (char ch : body) {
            if (ch == '"' || ch == '\'') continue;
            if (ch == ',' || ch == '[' || ch == ']') {
              cur = trim(cur);
              if (!cur.empty()) c.watch_paths.push_back(cur);
              cur.clear();
            } else cur.push_back(ch);
          }
          cur = trim(cur);
          if (!cur.empty()) c.watch_paths.push_back(cur);
        }
      }
    } else if (section == "excludes") {
      if (key == "paths" || key == "extra") {
        std::string body = unquote(val);
        if (!body.empty() && body.front() == '[') {
          std::string cur;
          for (char ch : body) {
            if (ch == '"' || ch == '\'') continue;
            if (ch == ',' || ch == '[' || ch == ']') {
              cur = trim(cur);
              if (!cur.empty()) c.excludes.push_back(cur);
              cur.clear();
            } else cur.push_back(ch);
          }
        } else if (!body.empty()) {
          c.excludes.push_back(body);
        }
      }
    }
  }
  return c;
}

void Config::save(const std::string& path) const {
  std::ostringstream o;
  o << "# /etc/root-protection/config.toml\n\n";
  o << "[general]\n";
  o << "enabled = " << (enabled ? "true" : "false") << "\n";
  o << "snapshot_dir = \"" << snapshot_dir << "\"\n";
  o << "backup_dir = \"" << backup_dir << "\"\n";
  o << "boot_sync = " << (boot_sync ? "true" : "false") << "\n";
  o << "boot_snapshot = " << (boot_snapshot ? "true" : "false") << "\n\n";
  o << "[retention]\n";
  o << "number_limit = " << retention.number_limit << "\n";
  o << "number_limit_important = " << retention.number_limit_important << "\n";
  o << "timeline_limit_daily = " << retention.daily << "\n";
  o << "timeline_limit_weekly = " << retention.weekly << "\n";
  o << "timeline_limit_monthly = " << retention.monthly << "\n";
  o << "dnf_limit = " << retention.dnf_limit << "\n";
  o << "empty_pre_post_cleanup = " << (retention.empty_pre_post_cleanup ? "true" : "false") << "\n\n";
  o << "[health]\n";
  o << "warn_data_percent = " << warn_data_percent << "\n";
  o << "crit_data_percent = " << crit_data_percent << "\n";
  o << "refuse_create_on_crit = " << (refuse_create_on_crit ? "true" : "false") << "\n";
  o << "wall_on_crit = " << (wall_on_crit ? "true" : "false") << "\n\n";
  o << "[guard]\n";
  o << "enabled = " << (guard_enabled ? "true" : "false") << "\n";
  o << "interactive_only = " << (guard_interactive_only ? "true" : "false") << "\n";
  o << "require_confirm = " << (guard_require_confirm ? "true" : "false") << "\n";
  o << "allow_force_env = " << (guard_allow_force ? "true" : "false") << "\n";
  o << "log_path = \"" << guard_log << "\"\n";
  o << "protected_paths = [";
  for (size_t i = 0; i < guard_protected_paths.size(); ++i) {
    if (i) o << ", ";
    o << "\"" << guard_protected_paths[i] << "\"";
  }
  o << "]\n\n";
  o << "[dnf]\n";
  o << "pre_post_snapshots = " << (dnf_pre_post ? "true" : "false") << "\n";
  o << "sync_boot_after = " << (dnf_sync_boot ? "true" : "false") << "\n\n";
  o << "[watch]\n";
  o << "enabled = " << (watch_enabled ? "true" : "false") << "\n";
  o << "rate_limit_sec = " << watch_rate_limit_sec << "\n";
  o << "paths = [";
  for (size_t i = 0; i < watch_paths.size(); ++i) {
    if (i) o << ", ";
    o << "\"" << watch_paths[i] << "\"";
  }
  o << "]\n";
  atomicWrite(path, o.str());
}

std::string Config::storePath() const {
  if (!snapshot_dir.empty()) return snapshot_dir;
  std::string stamp = std::string(kStateDir) + "/store-path";
  if (isFile(stamp)) {
    auto p = trim(readFile(stamp));
    if (!p.empty()) return p;
  }
  return kDefaultSnapDir;
}

std::string Config::backupPath() const {
  return backup_dir.empty() ? kDefaultBackupDir : backup_dir;
}

}
