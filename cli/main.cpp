#include "orp/Backup.hpp"
#include "orp/Boot.hpp"
#include "orp/Config.hpp"
#include "orp/Detect.hpp"
#include "orp/Guard.hpp"
#include "orp/Health.hpp"
#include "orp/Service.hpp"
#include "orp/FastSnap.hpp"
#include "orp/Snap.hpp"
#include "orp/Util.hpp"
#include <csignal>
#include <iostream>
#include <cstring>
#include <sys/prctl.h>

using namespace orp;

static void usage() {
  std::cerr <<
    "root-protection - Oreon backup, restore, and root protection\n\n"
    "usage: root-protection <command> [args]\n\n"
    "  doctor                         check layout and deps\n"
    "  enable|disable|status          protection lifecycle\n"
    "  snap [reason]                  create snapshot (default reason: manual)\n"
    "  list                           list snapshots\n"
    "  rollback <id> [--merge]        GRUB overlay boot, or permanent merge\n"
    "  backup [--dest PATH]           full/external backup\n"
    "  restore-backup <id> [--target PATH] [--dest PATH]\n"
    "  prune                          apply retention\n"
    "  verify <id>                    verify snapshot integrity\n"
    "  pin|unpin <id>                 pin/unpin snapshot\n"
    "  delete <id>                    delete snapshot\n"
    "  restore-files <id> <path...>   file-level restore\n"
    "  health                         disk health for snap store\n"
    "  sync-boot                      refresh GRUB overlay entries\n"
    "  guard status|on|off [--for D]  root-dir deletion guard\n"
    "  create ...                     alias for snap (dnf hook compatible)\n"
    "  snapshot-daily|snapshot-weekly timer helpers\n"
    "  version\n";
}

static Config loadCfg(int argc, char** argv) {
  std::string path = kDefaultConfigPath;
  for (int i = 1; i < argc - 1; ++i) {
    if (std::string(argv[i]) == "--config") path = argv[++i];
  }
  return Config::load(path);
}

static int argId(int argc, char** argv, int start = 2) {
  if (start >= argc) throw Error("missing snapshot id");
  return std::stoi(argv[start]);
}

static void onCancelSignal(int) {
  orp::requestSnapCancel();
}

static void installSignalHandlers() {
  struct sigaction sa{};
  sa.sa_handler = onCancelSignal;
  sigemptyset(&sa.sa_mask);
  sa.sa_flags = 0;
  sigaction(SIGINT, &sa, nullptr);
  sigaction(SIGTERM, &sa, nullptr);
  sigaction(SIGHUP, &sa, nullptr);
  signal(SIGPIPE, SIG_IGN);
}

int main(int argc, char** argv) {
  installSignalHandlers();
  if (argc < 2) { usage(); return 2; }
  std::string cmd = argv[1];
  try {
    if (cmd == "version" || cmd == "--version") {
      std::cout << "root-protection 2.2.0\n";
      return 0;
    }
    if (cmd == "help" || cmd == "-h" || cmd == "--help") { usage(); return 0; }

    auto cfg = loadCfg(argc, argv);

    if (cmd == "guard-check") {
      std::string gcmd;
      std::vector<std::string> gargs;
      int i = 2;
      for (; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--cmd" && i + 1 < argc) { gcmd = argv[++i]; }
        else if (a == "--config" && i + 1 < argc) { ++i; }
        else if (a == "--") { ++i; break; }
        else if (gcmd.empty()) { gcmd = a; }
      }
      for (; i < argc; ++i) gargs.push_back(argv[i]);
      if (gcmd.empty()) return 0;
      return guardCheck(cfg, gcmd, gargs);
    }
    if (cmd == "guard") {
      std::string sub = "status";
      int gi = 2;
      for (; gi < argc; ++gi) {
        std::string a = argv[gi];
        if (a == "--config" && gi + 1 < argc) { ++gi; continue; }
        sub = a; ++gi; break;
      }
      if (sub == "status") { std::cout << guardStatusText(cfg); return 0; }
      if (sub == "on") return guardOn();
      if (sub == "off") {
        std::string dur = "10m";
        for (int j = gi; j < argc; ++j) {
          std::string a = argv[j];
          if ((a == "--for" || a == "-f") && j + 1 < argc) dur = argv[++j];
          else if (a.rfind("--for=", 0) == 0) dur = a.substr(6);
          else if (a[0] != '-') dur = a;
        }
        return guardOff(dur);
      }
      throw Error("usage: guard status|on|off [--for DURATION]");
    }

    if (cmd == "doctor") {
      auto L = detectLayout();
      std::cout << doctorText(&L);
      return L.ok() ? 0 : 1;
    }
    if (cmd == "status") {
      std::cout << statusText(cfg);
      return 0;
    }
    if (cmd == "health") {
      auto h = checkHealth(cfg);
      std::cout << h.level << " " << h.message << "\n";
      if (h.level == "crit") return 2;
      if (h.level == "warn") return 1;
      return 0;
    }
    if (cmd == "enable") {
      requireRoot();
      std::cout << enableProtection(cfg) << "\n";
      return 0;
    }
    if (cmd == "disable") {
      requireRoot();
      std::cout << disableProtection(cfg) << "\n";
      return 0;
    }
    if (cmd == "list") {
      auto snaps = listSnapshots(cfg);
      if (snaps.empty()) { std::cout << "no snapshots\n"; return 0; }
      std::cout << "#      reason     date                 pin  engine   description\n";
      for (auto& s : snaps) {
        std::cout << s.id << "\t" << s.reason << "\t" << s.time << "\t"
                  << (s.pinned ? "Y" : ".") << "\t" << s.engine << "\t"
                  << s.description << "\n";
      }
      return 0;
    }
    if (cmd == "snap" || cmd == "create" || cmd == "snapshot-daily" || cmd == "snapshot-weekly") {
      requireRoot();
      if (!cfg.enabled && cmd != "create") {
        bool force = false;
        for (int i = 2; i < argc; ++i) if (std::string(argv[i]) == "--force") force = true;
        if (!force && cmd == "snap") throw Error("disabled. run enable or pass --force via create");
      }
      std::string reason = "manual";
      std::string desc;
      std::string type = "single";
      int pre = 0;
      bool important = false;
      bool sync_boot = true;
      bool force = false;
      int lock_timeout_sec = -1;
      bool require_baseline = false;
      pid_t watch_pid = 0;
      if (cmd == "snapshot-daily") { reason = "timer"; desc = "daily"; }
      else if (cmd == "snapshot-weekly") { reason = "timer"; desc = "weekly"; important = true; }
      else if (cmd == "snap" && argc >= 3 && argv[2][0] != '-') {
        reason = argv[2];
        desc = reason;
      }
      for (int i = 2; i < argc; ++i) {
        std::string a = argv[i];
        if ((a == "-d" || a == "--description") && i + 1 < argc) desc = argv[++i];
        else if (a == "--type" && i + 1 < argc) type = argv[++i];
        else if (a == "--pre-number" && i + 1 < argc) pre = std::stoi(argv[++i]);
        else if (a == "--important") important = true;
        else if (a == "--no-boot") sync_boot = false;
        else if (a == "--force") force = true;
        else if (a == "--no-wait") lock_timeout_sec = 0;
        else if (a == "--lock-timeout" && i + 1 < argc) lock_timeout_sec = std::stoi(argv[++i]);
        else if (a == "--require-baseline") require_baseline = true;
        else if (a == "--watch-pid" && i + 1 < argc) watch_pid = static_cast<pid_t>(std::stoi(argv[++i]));
        else if (a == "--cleanup" && i + 1 < argc) { (void)argv[++i]; }
        else if (a == "--timeline") {}
      }
      if (watch_pid > 1) {
        prctl(PR_SET_PDEATHSIG, SIGTERM);
      }
      if (cmd == "create" && desc.find("dnf") != std::string::npos) reason = "dnf";
      if (!cfg.enabled && !force && cmd == "create") throw Error("disabled");
      if (!cfg.enabled && force) { }
      int n = createSnapshot(cfg, reason, desc.empty() ? reason : desc, type, pre, important, sync_boot,
                             lock_timeout_sec, require_baseline, watch_pid);
      std::cout << "created snapshot #" << n << "\n";
      return 0;
    }
    if (cmd == "delete") {
      requireRoot();
      int id = argId(argc, argv);
      deleteSnapshot(cfg, id);
      std::cout << "deleted snapshot #" << id << "\n";
      return 0;
    }
    if (cmd == "pin" || cmd == "unpin") {
      requireRoot();
      int id = argId(argc, argv);
      pinSnapshot(cfg, id, cmd == "pin");
      std::cout << (cmd == "pin" ? "pinned" : "unpinned") << " snapshot #" << id << "\n";
      return 0;
    }
    if (cmd == "verify") {
      int id = argId(argc, argv);
      std::string detail;
      bool ok = verifySnapshot(cfg, id, &detail);
      std::cout << (ok ? "ok" : "FAIL") << " #" << id << " " << detail << "\n";
      return ok ? 0 : 1;
    }
    if (cmd == "prune" || cmd == "cleanup") {
      requireRoot();
      auto del = pruneSnapshots(cfg);
      std::cout << "prune done, deleted " << del.size() << " snapshot(s)\n";
      return 0;
    }
    if (cmd == "rollback") {
      requireRoot();
      int id = argId(argc, argv);
      bool merge = false;
      for (int i = 3; i < argc; ++i) if (std::string(argv[i]) == "--merge") merge = true;
      if (merge) std::cout << rollbackMerge(cfg, id) << "\n";
      else std::cout << rollbackBoot(cfg, id) << "\n";
      return 0;
    }
    if (cmd == "sync-boot") {
      requireRoot();
      int n = syncAllBootEntries(cfg);
      std::cout << "boot sync done (" << n << " new entries)\n";
      return 0;
    }
    if (cmd == "backup") {
      requireRoot();
      std::string dest;
      for (int i = 2; i < argc - 1; ++i)
        if (std::string(argv[i]) == "--dest") dest = argv[++i];
      auto b = createBackup(cfg, dest);
      std::cout << "created backup " << b.id << " size=" << b.size
                << " checksum=" << b.checksum << "\n";
      return 0;
    }
    if (cmd == "list-backups") {
      std::string dest;
      for (int i = 2; i < argc - 1; ++i)
        if (std::string(argv[i]) == "--dest") dest = argv[++i];
      auto list = listBackups(cfg, dest);
      if (list.empty()) { std::cout << "no backups\n"; return 0; }
      for (auto& b : list)
        std::cout << b.id << "\t" << b.time << "\t" << b.size << "\t" << b.method << "\n";
      return 0;
    }
    if (cmd == "restore-backup") {
      requireRoot();
      if (argc < 3) throw Error("missing backup id");
      std::string id = argv[2];
      std::string target = "/";
      std::string dest;
      for (int i = 3; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--target" && i + 1 < argc) target = argv[++i];
        else if (a == "--dest" && i + 1 < argc) dest = argv[++i];
      }
      restoreBackup(cfg, id, target, dest);
      std::cout << "restored backup " << id << " to " << target << "\n";
      return 0;
    }
    if (cmd == "verify-backup") {
      if (argc < 3) throw Error("missing backup id");
      std::string dest;
      for (int i = 3; i < argc - 1; ++i)
        if (std::string(argv[i]) == "--dest") dest = argv[++i];
      bool ok = verifyBackup(cfg, argv[2], dest);
      std::cout << (ok ? "ok" : "FAIL") << " " << argv[2] << "\n";
      return ok ? 0 : 1;
    }
    if (cmd == "restore-files") {
      requireRoot();
      int id = argId(argc, argv);
      std::vector<std::string> paths;
      for (int i = 3; i < argc; ++i) paths.push_back(argv[i]);
      if (paths.empty()) throw Error("provide one or more paths");
      std::cout << fileLevelRestore(cfg, id, paths) << "\n";
      return 0;
    }
    if (cmd == "set") {
      requireRoot();
      if (argc < 3) throw Error("usage: set section.key=value");
      for (int i = 2; i < argc; ++i) {
        std::string kv = argv[i];
        auto eq = kv.find('=');
        if (eq == std::string::npos) continue;
        auto key = kv.substr(0, eq);
        auto val = kv.substr(eq + 1);
        if (key == "general.enabled") cfg.enabled = (val == "true");
        else if (key == "guard.enabled") cfg.guard_enabled = (val == "true");
        else if (key == "watch.enabled") cfg.watch_enabled = (val == "true");
        else if (key == "dnf.pre_post_snapshots") cfg.dnf_pre_post = (val == "true");
        else if (key == "retention.number_limit") cfg.retention.number_limit = std::stoi(val);
        else if (key == "retention.daily") cfg.retention.daily = std::stoi(val);
        else if (key == "retention.weekly") cfg.retention.weekly = std::stoi(val);
        else if (key == "retention.dnf_limit") cfg.retention.dnf_limit = std::stoi(val);
        else if (key == "general.snapshot_dir") cfg.snapshot_dir = val;
        else if (key == "general.backup_dir") cfg.backup_dir = val;
      }
      cfg.save();
      std::cout << "config updated\n";
      return 0;
    }

    usage();
    return 2;
  } catch (const SkipError& e) {
    std::cerr << "skipped: " << e.what() << "\n";
    return 75;
  } catch (const std::exception& e) {
    std::cerr << "error: " << e.what() << "\n";
    return isSnapCancelled() ? 130 : 1;
  }
}
