#include "orp/Json.hpp"
#include "orp/Config.hpp"
#include "orp/FastSnap.hpp"
#include "orp/Snap.hpp"
#include "orp/Util.hpp"
#include <atomic>
#include <cassert>
#include <cstring>
#include <iostream>
#include <filesystem>
#include <fstream>
#include <cstdlib>
#include <sys/stat.h>
#include <sys/xattr.h>
#include <unistd.h>
#include <chrono>
#include <thread>
#include <sys/wait.h>

namespace fs = std::filesystem;

static int fails = 0;
#define CHECK(cond) do { if (!(cond)) { std::cerr << "FAIL " << #cond << " at " << __LINE__ << "\n"; ++fails; } } while(0)

int main() {
  using namespace orp;

  {
    Json j = Json::object();
    j["id"] = Json::number(42);
    j["name"] = Json::string("hello");
    j["ok"] = Json::boolean(true);
    auto text = j.dump();
    auto p = Json::parse(text);
    CHECK(p.getInt("id") == 42);
    CHECK(p.getString("name") == "hello");
    CHECK(p.getBool("ok") == true);
  }

  {
    auto c = Config::load("/nonexistent/path.toml");
    CHECK(c.enabled == false);
    CHECK(c.retention.daily == 7);
    CHECK(!c.excludes.empty());
  }

  {
    auto path = fs::temp_directory_path() / ("orp-cfg-" + std::to_string(getpid()) + ".toml");
    Config c;
    c.enabled = true;
    c.snapshot_dir = "/tmp/orp-snaps";
    c.retention.number_limit = 3;
    c.guard_enabled = false;
    c.save(path.string());
    auto loaded = Config::load(path.string());
    CHECK(loaded.enabled == true);
    CHECK(loaded.snapshot_dir == "/tmp/orp-snaps");
    CHECK(loaded.retention.number_limit == 3);
    CHECK(loaded.guard_enabled == false);
    fs::remove(path);
  }

  {
    ExcludeMatcher m(defaultExcludes());
    CHECK(!m.isExcluded("/dev", true));
    CHECK(m.childrenExcluded("/dev"));
    CHECK(m.isExcluded("/dev/null", false));
    CHECK(m.isExcluded("/lost+found", true));
    CHECK(m.isExcluded("/var/lib/root-protection/snaps", true));
    CHECK(m.isExcluded("/var/lib/root-protection/snaps/1/fs", true));
    CHECK(!m.isExcluded("/home", true));
    CHECK(m.childrenExcluded("/home"));
    CHECK(m.isExcluded("/home/alice", true));
    CHECK(!m.isExcluded("/root", true));
    CHECK(m.childrenExcluded("/root"));
    CHECK(m.isExcluded("/root/.bashrc", false));
    CHECK(!m.isExcluded("/etc/hosts", false));
    CHECK(m.isExcluded("/swapfile", false));
    CHECK(m.isExcluded("/var/log/journal/abc", false));
    CHECK(m.isExcluded("/var/lib/libvirt/images/vm.qcow2", false));
    CHECK(m.isExcluded("/var/lib/containers/overlay", true));
    CHECK(m.isExcluded("/var/lib/docker/overlay2", true));
  }

  {
    auto base = fs::temp_directory_path() / ("orp-fastsnap-" + std::to_string(getpid()));
    fs::remove_all(base);
    auto src = base / "src";
    auto snap1 = base / "snap1";
    auto snap2 = base / "snap2";
    auto snap3 = base / "snap3";

    fs::create_directories(src / "etc");
    fs::create_directories(src / "usr/bin");
    fs::create_directories(src / "dev");
    fs::create_directories(src / "lost+found");
    fs::create_directories(src / "home/alice/.cache");
    fs::create_directories(src / "home/alice/docs");

    atomicWrite((src / "etc/hosts").string(), "127.0.0.1 localhost\n");
    atomicWrite((src / "etc/secret").string(), "topsecret");
    chmod((src / "etc/secret").c_str(), 0600);
    atomicWrite((src / "usr/bin/app").string(), "binary-data-12345");
    chmod((src / "usr/bin/app").c_str(), 0755);
    CHECK(link((src / "usr/bin/app").c_str(), (src / "usr/bin/app-hl").c_str()) == 0);
    CHECK(symlink("app", (src / "usr/bin/app-sym").c_str()) == 0);
    CHECK(mkfifo((src / "etc/pipe").c_str(), 0644) == 0);
    atomicWrite((src / "dev/null").string(), "excluded");
    atomicWrite((src / "lost+found/junk").string(), "excluded");
    atomicWrite((src / "home/alice/.cache/c").string(), "excluded");
    atomicWrite((src / "home/alice/docs/note.txt").string(), "keep me");

    bool xattr_supported = (setxattr((src / "etc/hosts").c_str(), "user.orp", "v1", 2, 0) == 0);

    ExcludeMatcher matcher(defaultExcludes());

    auto r1 = createHardlinkTree(src.string(), snap1.string(), "", matcher, 4);
    CHECK(r1.changed == 3);
    CHECK(r1.files_total == 4);
    CHECK(r1.files_linked == 1);
    CHECK(r1.symlinks_created == 1);
    CHECK(r1.specials_created == 1);
    CHECK(isDir((snap1 / "dev").string()));
    CHECK(!pathExists((snap1 / "dev/null").string()));
    CHECK(!pathExists((snap1 / "lost+found").string()));
    CHECK(isDir((snap1 / "home").string()));
    CHECK(!pathExists((snap1 / "home/alice").string()));

    struct stat st_src{}, st_s1{}, st_hl1{}, st_hl2{}, st_sec{};
    CHECK(lstat((src / "etc/hosts").c_str(), &st_src) == 0);
    CHECK(lstat((snap1 / "etc/hosts").c_str(), &st_s1) == 0);
    CHECK(st_src.st_ino != st_s1.st_ino);
    CHECK(lstat((snap1 / "usr/bin/app").c_str(), &st_hl1) == 0);
    CHECK(lstat((snap1 / "usr/bin/app-hl").c_str(), &st_hl2) == 0);
    CHECK(st_hl1.st_ino == st_hl2.st_ino);
    CHECK((st_hl1.st_mode & 07777) == 0755);
    CHECK(lstat((snap1 / "etc/secret").c_str(), &st_sec) == 0);
    CHECK((st_sec.st_mode & 07777) == 0600);

    if (xattr_supported) {
      char buf[16]{};
      ssize_t n = getxattr((snap1 / "etc/hosts").c_str(), "user.orp", buf, sizeof(buf));
      CHECK(n == 2 && std::memcmp(buf, "v1", 2) == 0);
    }

    auto r2 = createHardlinkTree(src.string(), snap2.string(), snap1.string(), matcher, 4);
    CHECK(r2.changed == 0);
    CHECK(r2.size_unique == 0);
    CHECK(r2.files_linked == r2.files_total);
    struct stat st_s2{};
    CHECK(lstat((snap2 / "etc/hosts").c_str(), &st_s2) == 0);
    CHECK(st_s1.st_ino == st_s2.st_ino);

    usleep(5000);
    atomicWrite((src / "etc/hosts").string(), "127.0.0.1 localhost\n# changed\n");
    atomicWrite((src / "etc/newfile").string(), "brand new");
    if (xattr_supported) {
      CHECK(setxattr((src / "etc/hosts").c_str(), "user.orp", "v2", 2, 0) == 0);
    }

    auto r3 = createHardlinkTree(src.string(), snap3.string(), snap2.string(), matcher, 4);
    CHECK(r3.changed == 2);
    CHECK(readFile((snap3 / "etc/newfile").string()) == "brand new");
    if (xattr_supported) {
      char buf2[16]{}, buf3[16]{};
      CHECK(getxattr((snap2 / "etc/hosts").c_str(), "user.orp", buf2, sizeof(buf2)) == 2 && std::memcmp(buf2, "v1", 2) == 0);
      CHECK(getxattr((snap3 / "etc/hosts").c_str(), "user.orp", buf3, sizeof(buf3)) == 2 && std::memcmp(buf3, "v2", 2) == 0);
    }

    fs::remove_all(base);
  }

  {
    auto base = fs::temp_directory_path() / ("orp-cancel-" + std::to_string(getpid()));
    fs::remove_all(base);
    auto src = base / "src";
    auto dst1 = base / "dst1";
    auto dst2 = base / "dst2";
    auto dst3 = base / "dst3";
    fs::create_directories(src / "data");
    std::string big(5 * 1024 * 1024, 'A');
    big[0] = 'X';
    big[big.size() - 1] = 'Z';
    atomicWrite((src / "data/big.bin").string(), big);

    ExcludeMatcher matcher(defaultExcludes());
    auto rb = createHardlinkTree(src.string(), dst1.string(), "", matcher, 2);
    CHECK(rb.changed == 1);
    CHECK(readFile((dst1 / "data/big.bin").string()) == big);

    auto rb2 = createHardlinkTree(src.string(), dst2.string(), dst1.string(), matcher, 2);
    CHECK(rb2.changed == 0);
    CHECK(rb2.files_linked == 1);

    std::atomic<bool> cancel_flag{true};
    bool threw_cancel = false;
    try {
      createHardlinkTree(src.string(), dst3.string(), "", matcher, 2, &cancel_flag);
    } catch (const Error& e) {
      threw_cancel = std::string(e.what()).find("cancelled") != std::string::npos;
    }
    CHECK(threw_cancel);

    requestSnapCancel();
    CHECK(isSnapCancelled());
    bool threw_global = false;
    try {
      createHardlinkTree(src.string(), dst3.string(), "", matcher, 2);
    } catch (const Error& e) {
      threw_global = std::string(e.what()).find("cancelled") != std::string::npos;
    }
    CHECK(threw_global);
    resetSnapCancel();
    CHECK(!isSnapCancelled());

    auto lockdir = (base / "lockstore").string();
    {
      EngineLock l1(lockdir, -1);
      bool threw_busy = false;
      try {
        EngineLock l2(lockdir, 0);
      } catch (const SkipError&) {
        threw_busy = true;
      }
      CHECK(threw_busy);

      threw_busy = false;
      auto t0 = std::chrono::steady_clock::now();
      try {
        EngineLock l2(lockdir, 1);
      } catch (const SkipError& e) {
        threw_busy = std::string(e.what()).find("busy") != std::string::npos;
      }
      auto waited = std::chrono::steady_clock::now() - t0;
      CHECK(threw_busy);
      CHECK(waited >= std::chrono::milliseconds(900));
      CHECK(waited < std::chrono::seconds(5));
    }

    {
      std::atomic<bool> held{false};
      std::thread holder([&] {
        EngineLock l1(lockdir, -1);
        held = true;
        std::this_thread::sleep_for(std::chrono::milliseconds(400));
      });
      while (!held.load()) std::this_thread::sleep_for(std::chrono::milliseconds(5));
      bool acquired = false;
      auto t0 = std::chrono::steady_clock::now();
      try {
        EngineLock l2(lockdir, 10);
        acquired = true;
      } catch (const Error&) {
      }
      auto waited = std::chrono::steady_clock::now() - t0;
      holder.join();
      CHECK(acquired);
      CHECK(waited >= std::chrono::milliseconds(200));
      CHECK(waited < std::chrono::seconds(5));
    }

    {
      EngineLock l1(lockdir, -1);
      std::thread canceller([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        requestSnapCancel();
      });
      bool threw_cancel = false;
      auto t0 = std::chrono::steady_clock::now();
      try {
        EngineLock l2(lockdir, 10);
      } catch (const Error& e) {
        threw_cancel = std::string(e.what()).find("cancelled") != std::string::npos;
      }
      auto waited = std::chrono::steady_clock::now() - t0;
      canceller.join();
      CHECK(threw_cancel);
      CHECK(isSnapCancelled());
      CHECK(waited < std::chrono::seconds(5));
      resetSnapCancel();
    }

    {
      EngineLock l1(lockdir, -1);
      pid_t dead = fork();
      if (dead == 0) _exit(0);
      CHECK(dead > 1);
      int st = 0;
      waitpid(dead, &st, 0);
      bool threw_cancel = false;
      try {
        EngineLock l2(lockdir, 10, dead);
      } catch (const Error& e) {
        threw_cancel = std::string(e.what()).find("cancelled") != std::string::npos;
      }
      CHECK(threw_cancel);
      resetSnapCancel();
    }

    fs::remove_all(base);
  }


  {
    auto base = fs::temp_directory_path() / ("orp-ctime-" + std::to_string(getpid()));
    fs::remove_all(base);
    auto src = base / "src";
    auto snap1 = base / "snap1";
    auto snap2 = base / "snap2";
    fs::create_directories(src / "var/lib/data");
    atomicWrite((src / "var/lib/data/obj").string(), "same-content");
    ExcludeMatcher matcher(defaultExcludes());
    auto r1 = createHardlinkTree(src.string(), snap1.string(), "", matcher, 2);
    CHECK(r1.changed == 1);

    std::string tmp = (src / "var/lib/data/obj.hl").string();
    CHECK(link((src / "var/lib/data/obj").c_str(), tmp.c_str()) == 0);
    CHECK(unlink(tmp.c_str()) == 0);

    auto r2 = createHardlinkTree(src.string(), snap2.string(), snap1.string(), matcher, 2);
    CHECK(r2.changed == 0);
    CHECK(r2.files_linked == r2.files_total);
    struct stat a{}, b{};
    CHECK(lstat((snap1 / "var/lib/data/obj").c_str(), &a) == 0);
    CHECK(lstat((snap2 / "var/lib/data/obj").c_str(), &b) == 0);
    CHECK(a.st_ino == b.st_ino);
    fs::remove_all(base);
  }

  {
    ExcludeMatcher m({
      "/var/cache/*",
      "/usr/share/doc/**",
      "*.tmp",
      "/opt/nested/a/b",
      "keep/me",
    });
    const char* paths[] = {
      "/var", "/var/cache", "/var/cache/x", "/var/lib", "/var/lib/cache",
      "/usr", "/usr/share", "/usr/share/doc", "/usr/share/doc/pkg/readme",
      "/tmp/a.tmp", "/opt/nested/a/b", "/opt/nested/a/b/c", "/keep/me", "/other/keep/me",
      "/home", "/root",
    };
    for (const char* p : paths) {
      for (bool is_dir : {false, true}) {
        auto scope = m.scopeForDir(p);
        CHECK(m.isExcluded(p, is_dir) == m.isExcluded(p, is_dir, scope));
      }
    }
    CHECK(m.isExcluded("/var/cache/x", false));
    CHECK(m.isExcluded("/usr/share/doc/pkg/readme", false));
    CHECK(m.isExcluded("/tmp/a.tmp", false));
    CHECK(m.isExcluded("/opt/nested/a/b", true));
    CHECK(!m.isExcluded("/var/lib", true));
  }


  {
    auto base = fs::temp_directory_path() / ("orp-prune-" + std::to_string(getpid()));
    fs::remove_all(base);
    auto src = base / "src";
    auto dst = base / "dst";
    fs::create_directories(src / "var/cache/pkg");
    fs::create_directories(src / "var/lib/keep");
    fs::create_directories(src / "usr/share/doc/pkg");
    fs::create_directories(src / "opt/nested/a/b");
    fs::create_directories(src / "etc");
    atomicWrite((src / "var/cache/pkg/a").string(), "x");
    atomicWrite((src / "var/lib/keep/b").string(), "keep");
    atomicWrite((src / "usr/share/doc/pkg/readme").string(), "doc");
    atomicWrite((src / "opt/nested/a/b/c").string(), "nested");
    atomicWrite((src / "etc/skip.tmp").string(), "tmp");
    atomicWrite((src / "etc/hosts").string(), "hosts");
    ExcludeMatcher m({"/var/cache/*", "/usr/share/doc/**", "*.tmp", "/opt/nested/a/b"});
    createHardlinkTree(src.string(), dst.string(), "", m, 2);
    CHECK(isDir((dst / "var/cache").string()));
    CHECK(!pathExists((dst / "var/cache/pkg").string()));
    CHECK(pathExists((dst / "var/lib/keep/b").string()));
    CHECK(isDir((dst / "usr/share/doc").string()));
    CHECK(!pathExists((dst / "usr/share/doc/pkg").string()));
    CHECK(!pathExists((dst / "opt/nested/a/b").string()));
    CHECK(!pathExists((dst / "etc/skip.tmp").string()));
    CHECK(pathExists((dst / "etc/hosts").string()));
    fs::remove_all(base);
  }

  CHECK(trim("  x  ") == "x");
  CHECK(!nowStamp().empty());
  CHECK(which("ls") == true);

  if (fails) {
    std::cerr << fails << " checks failed\n";
    return 1;
  }
  std::cout << "all tests passed\n";
  return 0;
}
