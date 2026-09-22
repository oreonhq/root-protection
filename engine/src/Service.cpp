#include "orp/Service.hpp"
#include "orp/Detect.hpp"
#include "orp/Health.hpp"
#include "orp/Snap.hpp"
#include "orp/Util.hpp"
#include <sstream>

namespace orp {

static void systemctl(const std::vector<std::string>& args) {
  if (!which("systemctl")) return;
  std::vector<std::string> cmd = {"systemctl"};
  cmd.insert(cmd.end(), args.begin(), args.end());
  run(cmd, false);
}

std::string enableProtection(Config& cfg) {
  auto layout = detectLayout();
  if (!layout.ok()) throw Error("doctor failed; fix issues before enable");
  ensureDir(cfg.storePath(), 0700);
  ensureDir(cfg.backupPath(), 0700);
  ensureDir(kStateDir);
  ensureDir("/etc/root-protection");
  ensureDir("/var/log/root-protection");
  cfg.enabled = true;
  cfg.save();
  atomicWrite(std::string(kStateDir) + "/store-path", cfg.storePath() + "\n");

  systemctl({"enable", "--now", "root-protection-snapshot.timer"});
  systemctl({"enable", "--now", "root-protection-health.timer"});
  systemctl({"enable", "--now", "orpd.service"});

  int n = 0;
  try {
    n = createSnapshot(cfg, "manual", "enable baseline", "single", 0, true, true);
  } catch (const std::exception& e) {
    return "enabled (baseline snap failed: " + std::string(e.what()) + ")";
  }
  std::ostringstream o;
  o << "root-protection enabled\n";
  o << "baseline snapshot #" << n << " created\n";
  o << "timers: snapshot + health active\n";
  o << "soft guard: " << (cfg.guard_enabled ? "on" : "off");
  return o.str();
}

std::string disableProtection(Config& cfg) {
  cfg.enabled = false;
  cfg.save();
  systemctl({"disable", "--now", "root-protection-snapshot.timer"});
  systemctl({"disable", "--now", "root-protection-health.timer"});
  systemctl({"disable", "--now", "orpd.service"});
  return "root-protection disabled (existing snaps kept under " + cfg.storePath() + ")";
}

std::string statusText(const Config& cfg) {
  std::ostringstream o;
  o << "root-protection status\n";
  o << "======================\n";
  o << "enabled     : " << (cfg.enabled ? "yes" : "no") << "\n";
  o << "snap store  : " << cfg.storePath() << "\n";
  o << "backup dir  : " << cfg.backupPath() << "\n";
  o << "guard       : " << (cfg.guard_enabled ? "on" : "off") << "\n";
  o << "watch       : " << (cfg.watch_enabled ? "on" : "off") << "\n";
  o << "dnf hooks   : " << (cfg.dnf_pre_post ? "on" : "off") << "\n";
  auto snaps = listSnapshots(cfg);
  o << "snapshots   : " << snaps.size() << "\n";
  if (!snaps.empty()) {
    auto& last = snaps.back();
    o << "last snap   : #" << last.id << " " << last.time << " (" << last.reason << ")\n";
  }
  auto h = checkHealth(cfg);
  o << "disk health : " << h.level << " (" << h.used_percent << "% used)\n";
  auto layout = detectLayout();
  o << "root fs     : " << layout.fstype << "\n";
  o << "engine      : " << (layout.btrfs ? "btrfs+hardlink" : "hardlink") << "\n";
  return o.str();
}

}
