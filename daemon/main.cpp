#include "orp/Config.hpp"
#include "orp/Snap.hpp"
#include "orp/Util.hpp"
#include <sys/inotify.h>
#include <sys/select.h>
#include <unistd.h>
#include <csignal>
#include <cstring>
#include <iostream>
#include <chrono>
#include <vector>

static volatile sig_atomic_t g_run = 1;
static void onSig(int) { g_run = 0; }

int main(int argc, char** argv) {
  (void)argc; (void)argv;
  signal(SIGTERM, onSig);
  signal(SIGINT, onSig);

  using namespace orp;
  auto cfg = Config::load();
  if (!cfg.watch_enabled) {
    while (g_run) {
      sleep(30);
      cfg = Config::load();
      if (cfg.watch_enabled) break;
    }
  }

  int fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
  if (fd < 0) {
    std::cerr << "orpd: inotify_init failed\n";
    return 1;
  }

  std::vector<int> wds;
  auto addWatches = [&](const Config& c) {
    for (int wd : wds) inotify_rm_watch(fd, wd);
    wds.clear();
    for (auto& p : c.watch_paths) {
      int wd = inotify_add_watch(fd, p.c_str(),
        IN_CREATE | IN_DELETE | IN_MODIFY | IN_MOVED_TO | IN_MOVED_FROM | IN_ATTRIB);
      if (wd >= 0) wds.push_back(wd);
    }
  };
  addWatches(cfg);

  auto last_snap = std::chrono::steady_clock::now() - std::chrono::hours(1);
  int event_burst = 0;

  std::cerr << "orpd: watching " << cfg.watch_paths.size() << " paths\n";

  while (g_run) {
    fd_set rfds;
    FD_ZERO(&rfds);
    FD_SET(fd, &rfds);
    timeval tv{5, 0};
    int ready = select(fd + 1, &rfds, nullptr, nullptr, &tv);
    cfg = Config::load();
    if (!cfg.watch_enabled || !cfg.enabled) {
      sleep(5);
      continue;
    }
    if (ready > 0 && FD_ISSET(fd, &rfds)) {
      char buf[4096];
      ssize_t n = read(fd, buf, sizeof(buf));
      if (n > 0) {
        for (char* p = buf; p < buf + n; ) {
          auto* ev = reinterpret_cast<inotify_event*>(p);
          event_burst++;
          p += sizeof(inotify_event) + ev->len;
        }
      }
    }

    auto now = std::chrono::steady_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(now - last_snap).count();
    if (event_burst >= 50 && elapsed >= cfg.watch_rate_limit_sec) {
      try {
        int id = createSnapshot(cfg, "guard", "critical-path mass change", "single", 0, false, true);
        std::cerr << "orpd: auto-snap #" << id << " after " << event_burst << " events\n";
        last_snap = now;
      } catch (const std::exception& e) {
        std::cerr << "orpd: snap failed: " << e.what() << "\n";
      }
      event_burst = 0;
    } else if (elapsed > cfg.watch_rate_limit_sec * 2) {
      event_burst = 0;
    }
  }
  close(fd);
  return 0;
}
