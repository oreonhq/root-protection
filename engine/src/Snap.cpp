#include "orp/Snap.hpp"
#include "orp/Boot.hpp"
#include "orp/Detect.hpp"
#include "orp/FastSnap.hpp"
#include "orp/Health.hpp"
#include "orp/Json.hpp"
#include "orp/Util.hpp"
#include <sys/file.h>
#include <fcntl.h>
#include <unistd.h>
#include <filesystem>
#include <algorithm>
#include <sstream>
#include <ctime>
#include <set>
#include <map>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <thread>

namespace fs = std::filesystem;
namespace orp {

EngineLock::EngineLock(const std::string& store, int lock_timeout_sec, pid_t watch_pid) {
  ensureDir(store);
  std::string lock = store + "/.engine.lock";
  fd_ = open(lock.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0644);
  if (fd_ < 0) throw Error("cannot open engine lock");
  auto give_up = [&]() {
    close(fd_);
    fd_ = -1;
  };
  auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(lock_timeout_sec > 0 ? lock_timeout_sec : 0);
  while (true) {
    if (flock(fd_, LOCK_EX | LOCK_NB) == 0) return;
    int err = errno;
    if (err != EINTR && err != EWOULDBLOCK && err != EAGAIN) {
      give_up();
      throw Error("cannot lock snapshot engine");
    }
    if (isSnapCancelled() || (watch_pid > 1 && kill(watch_pid, 0) != 0 && errno == ESRCH)) {
      give_up();
      requestSnapCancel();
      throw Error("snapshot cancelled");
    }
    if (err != EINTR && (lock_timeout_sec == 0 ||
        (lock_timeout_sec > 0 && std::chrono::steady_clock::now() >= deadline))) {
      give_up();
      throw SkipError("snapshot engine busy");
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(75));
  }
}

EngineLock::~EngineLock() {
  if (fd_ >= 0) {
    flock(fd_, LOCK_UN);
    close(fd_);
  }
}

std::string snapFs(const std::string& store, int id) {
  return store + "/" + std::to_string(id) + "/fs";
}
std::string snapInfoPath(const std::string& store, int id) {
  return store + "/" + std::to_string(id) + "/info.json";
}

static SnapshotInfo infoFromJson(const Json& j) {
  SnapshotInfo s;
  s.id = static_cast<int>(j.getInt("id", j.getInt("number", 0)));
  s.time = j.getString("time", j.getString("date", ""));
  s.reason = j.getString("reason", "manual");
  s.description = j.getString("description", "");
  s.type = j.getString("type", "single");
  s.cleanup = j.getString("cleanup", "number");
  s.user = j.getString("user", "");
  s.hostname = j.getString("hostname", "");
  s.kernel = j.getString("kernel", "");
  s.fs_type = j.getString("fs_type", "");
  s.engine = j.getString("engine", "hardlink");
  s.size_unique = j.getInt("size_unique", 0);
  s.size_logical = j.getInt("size_logical", 0);
  s.pinned = j.getBool("pinned", false);
  s.important = j.getBool("important", false);
  s.changed = static_cast<int>(j.getInt("changed", -1));
  s.pre = static_cast<int>(j.getInt("pre", 0));
  return s;
}

static Json infoToJson(const SnapshotInfo& s) {
  Json j = Json::object();
  j["id"] = Json::number(s.id);
  j["number"] = Json::number(s.id);
  j["time"] = Json::string(s.time);
  j["date"] = Json::string(s.time);
  j["reason"] = Json::string(s.reason);
  j["description"] = Json::string(s.description);
  j["type"] = Json::string(s.type);
  j["cleanup"] = Json::string(s.cleanup);
  j["user"] = Json::string(s.user);
  j["hostname"] = Json::string(s.hostname);
  j["kernel"] = Json::string(s.kernel);
  j["fs_type"] = Json::string(s.fs_type);
  j["engine"] = Json::string(s.engine);
  j["size_unique"] = Json::number(static_cast<double>(s.size_unique));
  j["size_logical"] = Json::number(static_cast<double>(s.size_logical));
  j["pinned"] = Json::boolean(s.pinned);
  j["important"] = Json::boolean(s.important);
  j["changed"] = Json::number(s.changed);
  j["pre"] = Json::number(s.pre);
  return j;
}

SnapshotInfo readInfo(const std::string& store, int id) {
  auto p = snapInfoPath(store, id);
  if (!isFile(p)) throw Error("snapshot #" + std::to_string(id) + " not found");
  auto info = infoFromJson(Json::parse(readFile(p)));
  info.id = id;
  return info;
}

void writeInfo(const std::string& store, int id, const SnapshotInfo& info) {
  auto copy = info;
  copy.id = id;
  atomicWrite(snapInfoPath(store, id), infoToJson(copy).dump());
}

std::vector<int> listNumbers(const std::string& store) {
  std::vector<int> nums;
  if (!isDir(store)) return nums;
  for (auto& ent : fs::directory_iterator(store)) {
    if (!ent.is_directory()) continue;
    auto name = ent.path().filename().string();
    if (name.empty() || name[0] == '.') continue;
    bool digits = true;
    for (char c : name) if (!std::isdigit(static_cast<unsigned char>(c))) { digits = false; break; }
    if (!digits) continue;
    int n = std::stoi(name);
    if (n <= 0) continue;
    if (isFile(snapInfoPath(store, n)) && isDir(snapFs(store, n)))
      nums.push_back(n);
  }
  std::sort(nums.begin(), nums.end());
  return nums;
}

int nextNumber(const std::string& store) {
  auto nums = listNumbers(store);
  return nums.empty() ? 1 : nums.back() + 1;
}

static std::vector<std::string> buildExcludePatterns(const Config& cfg, const std::string& store) {
  auto patterns = cfg.excludes;
  patterns.push_back(store);
  patterns.push_back(store + "/**");
  patterns.push_back(kStateDir);
  return patterns;
}

static std::string writeExcludeFile(const Config& cfg, const std::string& store) {
  std::ostringstream o;
  for (auto& e : buildExcludePatterns(cfg, store)) o << e << "\n";
  auto path = store + "/.rsync-excludes";
  atomicWrite(path, o.str());
  return path;
}

static bool tryBtrfsSnapshot(const std::string& dest_fs) {
  if (!which("btrfs")) return false;
  auto r = run({"findmnt", "-n", "-o", "FSTYPE", "-T", "/"}, false);
  if (trim(r.out) != "btrfs") return false;
  ensureParent(dest_fs);
  auto rr = run({"btrfs", "subvolume", "snapshot", "-r", "/", dest_fs}, false);
  return rr.code == 0 && isDir(dest_fs);
}

static void removeSnapDir(const std::string& store, int id) {
  auto path = store + "/" + std::to_string(id);
  if (!isDir(path)) return;
  std::string engine;
  try { engine = readInfo(store, id).engine; } catch (...) {}
  if (engine == "btrfs" && which("btrfs")) {
    run({"btrfs", "subvolume", "delete", snapFs(store, id)}, false);
  }
  std::error_code ec;
  fs::remove_all(path, ec);
}

static FastSnapResult createTreeHardlink(
    const Config& cfg, const std::string& store, int number, int link_from, pid_t watch_pid,
    bool low_priority) {
  std::string dest_root = store + "/" + std::to_string(number);
  std::string dest_fs = dest_root + "/fs";
  std::string partial = store + "/.partial-" + std::to_string(number);
  if (pathExists(partial)) fs::remove_all(partial);
  ensureDir(partial + "/fs");

  std::string prev;
  if (link_from > 0) {
    auto p = snapFs(store, link_from);
    if (isDir(p)) prev = p;
  }

  ExcludeMatcher matcher(buildExcludePatterns(cfg, store));
  FastSnapResult res;
  try {
    FastSnapOptions opt;
    opt.watch_pid = watch_pid;
    opt.low_priority = low_priority;
    res = createHardlinkTree("/", partial + "/fs", prev, matcher, opt);
  } catch (...) {
    std::error_code ec;
    fs::remove_all(partial, ec);
    throw;
  }
  fs::rename(partial, dest_root);
  if (!isDir(dest_fs)) throw Error("snapshot tree missing after creation");
  return res;
}

int createSnapshot(Config& cfg, const std::string& reason,
                   const std::string& description,
                   const std::string& type,
                   int pre_number,
                   bool important,
                   bool sync_boot,
                   int lock_timeout_sec,
                   bool require_baseline,
                   pid_t watch_pid) {
  auto layout = detectLayout();
  if (!layout.ok()) {
    std::string msg = "layout not ok: ";
    for (size_t i = 0; i < layout.issues.size(); ++i) {
      if (i) msg += "; ";
      msg += layout.issues[i];
    }
    throw Error(msg);
  }
  assertCanCreate(cfg);
  auto store = cfg.storePath();
  ensureDir(store, 0700);
  ensureDir(kStateDir);
  atomicWrite(std::string(kStateDir) + "/store-path", store + "\n");

  int number = 0;
  int changed = -1;
  int64_t size_logical = 0;
  int64_t size_unique = 0;
  std::string engine = "hardlink";
  {
    EngineLock lock(store, lock_timeout_sec, watch_pid);
    auto nums = listNumbers(store);
    if (!layout.btrfs && require_baseline && nums.empty()) {
      throw SkipError("no baseline snapshot yet");
    }
    number = nums.empty() ? 1 : nums.back() + 1;
    int link_from = 0;
    if (type == "post" && pre_number > 0) link_from = pre_number;
    else if (!nums.empty()) link_from = nums.back();

    std::string dest_fs = snapFs(store, number);
    bool used_btrfs = false;
    if (layout.btrfs) {
      std::string partial = store + "/.partial-" + std::to_string(number);
      if (pathExists(partial)) fs::remove_all(partial);
      ensureDir(store + "/" + std::to_string(number));
      if (tryBtrfsSnapshot(dest_fs)) {
        used_btrfs = true;
        engine = "btrfs";
        changed = -1;
      } else {
        if (pathExists(store + "/" + std::to_string(number)))
          fs::remove_all(store + "/" + std::to_string(number));
      }
    }
    if (!used_btrfs) {
      bool low_priority = link_from == 0 || reason == "timer";
      auto res = createTreeHardlink(cfg, store, number, link_from, watch_pid, low_priority);
      changed = res.changed;
      size_logical = res.size_logical;
      size_unique = res.size_unique;
      engine = "hardlink";
    }

    SnapshotInfo info;
    info.id = number;
    info.time = nowStamp();
    info.reason = reason;
    info.description = description.empty() ? reason : description;
    info.type = type;
    info.cleanup = (reason == "timer") ? "timeline" : "number";
    info.user = currentUser();
    info.hostname = hostname();
    info.kernel = kernelRelease();
    info.fs_type = layout.fstype;
    info.engine = engine;
    info.important = important;
    info.changed = changed;
    info.pre = pre_number;
    info.size_logical = size_logical;
    info.size_unique = size_unique;
    writeInfo(store, number, info);
  }

  if (sync_boot && cfg.boot_sync) {
    try { syncEntryForSnapshot(cfg, number, description); } catch (...) {}
  }
  return number;
}

void deleteSnapshot(Config& cfg, int id, bool sync_boot) {
  auto store = cfg.storePath();
  auto info = readInfo(store, id);
  if (info.pinned) throw Error("snapshot #" + std::to_string(id) + " is pinned");
  if (sync_boot && cfg.boot_sync) {
    try { deleteEntryForSnapshot(cfg, id); } catch (...) {}
  }
  {
    EngineLock lock(store);
    removeSnapDir(store, id);
  }
  if (sync_boot && cfg.boot_sync) {
    try { refreshBootMenu(cfg); } catch (...) {}
  }
}

std::vector<SnapshotInfo> listSnapshots(const Config& cfg) {
  auto store = cfg.storePath();
  std::vector<SnapshotInfo> out;
  for (int n : listNumbers(store)) {
    try {
      out.push_back(readInfo(store, n));
    } catch (...) {}
  }
  return out;
}

void pinSnapshot(Config& cfg, int id, bool pinned) {
  auto store = cfg.storePath();
  EngineLock lock(store);
  auto info = readInfo(store, id);
  info.pinned = pinned;
  writeInfo(store, id, info);
}

void restoreTree(const Config& cfg, int id, const std::string& target) {
  auto store = cfg.storePath();
  auto src = snapFs(store, id);
  if (!isDir(src)) throw Error("snapshot #" + std::to_string(id) + " tree missing");
  auto excl = writeExcludeFile(cfg, store);
  std::vector<std::string> cmd = {
    "rsync", "-aAXH", "--numeric-ids", "--delete", "--one-file-system", "--info=stats2",
    "--exclude-from=" + excl,
    src + "/", target
  };
  if (target.back() != '/') cmd.back() += "/";
  run(cmd, true);
  if (which("sync")) run({"sync"}, false);
}

static std::tm parseDate(const std::string& value) {
  std::tm tm{};
  if (strptime(value.c_str(), "%Y-%m-%d %H:%M:%S", &tm) ||
      strptime(value.c_str(), "%Y-%m-%dT%H:%M:%S", &tm))
    return tm;
  time_t now = time(nullptr);
  localtime_r(&now, &tm);
  return tm;
}

static std::string bucket(const std::tm& tm, const std::string& kind) {
  char buf[64];
  if (kind == "daily") { strftime(buf, sizeof(buf), "%Y-%m-%d", &tm); return buf; }
  if (kind == "weekly") {
    char y[8]; strftime(y, sizeof(y), "%Y", &tm);
    char w[8]; strftime(w, sizeof(w), "%W", &tm);
    return std::string(y) + "-W" + w;
  }
  if (kind == "monthly") { strftime(buf, sizeof(buf), "%Y-%m", &tm); return buf; }
  strftime(buf, sizeof(buf), "%Y-%m-%d", &tm);
  return buf;
}

std::vector<int> pruneSnapshots(Config& cfg) {
  auto store = cfg.storePath();
  auto snaps = listSnapshots(cfg);
  std::set<int> keep;
  std::vector<SnapshotInfo> numbered, important, timeline, dnf;
  for (auto& s : snaps) {
    if (s.pinned) { keep.insert(s.id); continue; }
    if (s.reason == "dnf") dnf.push_back(s);
    if (s.cleanup == "timeline") timeline.push_back(s);
    else if (s.important) important.push_back(s);
    else numbered.push_back(s);
  }
  auto by_id = [](auto& a, auto& b) { return a.id < b.id; };
  std::sort(numbered.begin(), numbered.end(), by_id);
  std::sort(important.begin(), important.end(), by_id);
  std::sort(dnf.begin(), dnf.end(), by_id);
  int nl = cfg.retention.number_limit;
  int il = cfg.retention.number_limit_important;
  for (int i = std::max(0, (int)numbered.size() - nl); i < (int)numbered.size(); ++i)
    keep.insert(numbered[i].id);
  for (int i = std::max(0, (int)important.size() - il); i < (int)important.size(); ++i)
    keep.insert(important[i].id);
  for (int i = std::max(0, (int)dnf.size() - cfg.retention.dnf_limit); i < (int)dnf.size(); ++i)
    keep.insert(dnf[i].id);

  std::sort(timeline.begin(), timeline.end(), [](auto& a, auto& b) {
    return a.time > b.time;
  });
  auto keep_timeline = [&](const std::string& kind, int lim) {
    if (lim <= 0) return;
    std::set<std::string> seen;
    int n = 0;
    for (auto& s : timeline) {
      auto b = bucket(parseDate(s.time), kind);
      if (seen.count(b)) continue;
      seen.insert(b);
      keep.insert(s.id);
      if (++n >= lim) break;
    }
  };
  keep_timeline("daily", cfg.retention.daily);
  keep_timeline("weekly", cfg.retention.weekly);
  keep_timeline("monthly", cfg.retention.monthly);

  std::vector<int> deleted;
  EngineLock lock(store);
  if (cfg.retention.empty_pre_post_cleanup) {
    std::map<int, SnapshotInfo> by;
    for (auto& s : snaps) by[s.id] = s;
    for (auto& s : snaps) {
      if (s.type != "post" || s.changed != 0 || s.pre <= 0 || !by.count(s.pre)) continue;
      for (int n : {s.pre, s.id}) {
        if (by[n].pinned) continue;
        auto path = store + "/" + std::to_string(n);
        if (isDir(path)) {
          removeSnapDir(store, n);
          deleted.push_back(n);
          keep.erase(n);
        }
      }
    }
  }
  for (auto& s : snaps) {
    if (keep.count(s.id)) continue;
    if (std::find(deleted.begin(), deleted.end(), s.id) != deleted.end()) continue;
    if (s.pinned) continue;
    auto path = store + "/" + std::to_string(s.id);
    if (isDir(path)) {
      removeSnapDir(store, s.id);
      deleted.push_back(s.id);
    }
    try { deleteEntryForSnapshot(cfg, s.id); } catch (...) {}
  }
  if (!deleted.empty() && cfg.boot_sync) {
    for (int n : deleted) {
      try { deleteEntryForSnapshot(cfg, n); } catch (...) {}
    }
    try { refreshBootMenu(cfg); } catch (...) {}
  }
  return deleted;
}

bool verifySnapshot(const Config& cfg, int id, std::string* detail) {
  auto store = cfg.storePath();
  if (!isDir(snapFs(store, id)) || !isFile(snapInfoPath(store, id))) {
    if (detail) *detail = "missing tree or info.json";
    return false;
  }
  try {
    auto info = readInfo(store, id);
    if (detail) *detail = "ok engine=" + info.engine + " time=" + info.time;
    return true;
  } catch (const std::exception& e) {
    if (detail) *detail = e.what();
    return false;
  }
}

std::string fileLevelRestore(const Config& cfg, int id,
                             const std::vector<std::string>& paths,
                             const std::string& target) {
  auto store = cfg.storePath();
  auto src_root = snapFs(store, id);
  if (!isDir(src_root)) throw Error("snapshot missing");
  int n = 0;
  for (auto p : paths) {
    if (p.empty()) continue;
    if (p.front() != '/') p = "/" + p;
    auto src = src_root + p;
    auto dst = target;
    if (dst.back() == '/') dst.pop_back();
    dst += p;
    if (!pathExists(src)) throw Error("path not in snapshot: " + p);
    ensureParent(dst);
    run({"rsync", "-aAXH", src, dst}, true);
    ++n;
  }
  return "restored " + std::to_string(n) + " path(s) from snapshot #" + std::to_string(id);
}

}
