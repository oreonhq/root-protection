#include "orp/Backup.hpp"
#include "orp/Json.hpp"
#include "orp/Snap.hpp"
#include "orp/Util.hpp"
#include <filesystem>
#include <sstream>
#include <algorithm>
#include <iomanip>
#include <cctype>
#include <unistd.h>

namespace fs = std::filesystem;
namespace orp {

static std::string backupIndexPath(const std::string& dest) {
  return dest + "/index.json";
}

static Json loadIndex(const std::string& dest) {
  auto p = backupIndexPath(dest);
  if (!isFile(p)) return Json::object();
  try { return Json::parse(readFile(p)); } catch (...) { return Json::object(); }
}

static void saveIndex(const std::string& dest, const Json& j) {
  ensureDir(dest, 0700);
  atomicWrite(backupIndexPath(dest), j.dump());
}

static std::string sha256File(const std::string& path) {
  if (which("sha256sum")) {
    auto r = run({"sha256sum", path}, false);
    if (r.code == 0) {
      std::istringstream ss(r.out);
      std::string hash;
      ss >> hash;
      return hash;
    }
  }
  return "";
}

static std::string makeBackupId() {
  auto t = nowStamp();
  std::string id = "bak-";
  for (char c : t) {
    if (std::isdigit(static_cast<unsigned char>(c))) id.push_back(c);
  }
  id.push_back('-');
  id += std::to_string(getpid() % 10000);
  return id;
}

BackupInfo createBackup(const Config& cfg, const std::string& dest_in, int from_snap) {
  std::string dest = dest_in.empty() ? cfg.backupPath() : dest_in;
  ensureDir(dest, 0700);

  std::string source_tree;
  std::string label;
  if (from_snap > 0) {
    source_tree = snapFs(cfg.storePath(), from_snap);
    if (!isDir(source_tree)) throw Error("snapshot not found for backup");
    label = "snap-" + std::to_string(from_snap);
  } else {
    auto nums = listNumbers(cfg.storePath());
    if (!nums.empty()) {
      source_tree = snapFs(cfg.storePath(), nums.back());
      label = "snap-" + std::to_string(nums.back());
    }
  }

  std::string id = makeBackupId();
  std::string out_dir = dest + "/" + id;
  ensureDir(out_dir, 0700);
  std::string archive = out_dir + "/root.tar.zst";

  if (!which("tar")) throw Error("tar not installed");
  bool have_zstd = which("zstd");

  if (!source_tree.empty()) {
    std::vector<std::string> cmd = {"tar", "-C", source_tree, "-cf", archive};
    if (have_zstd) {
      cmd = {"tar", "-C", source_tree, "-I", "zstd -T0 -3", "-cf", archive, "."};
    } else {
      archive = out_dir + "/root.tar.gz";
      cmd = {"tar", "-C", source_tree, "-czf", archive, "."};
    }
    run(cmd, true);
  } else {
    auto excl = cfg.storePath() + "/.backup-excludes";
    std::ostringstream eo;
    for (auto& e : cfg.excludes) {
      std::string x = e;
      if (!x.empty() && x.front() == '/') x = x.substr(1);
      eo << x << "\n";
    }
    atomicWrite(excl, eo.str());
    if (have_zstd) {
      run({"tar", "-C", "/", "--exclude-from=" + excl, "-I", "zstd -T0 -3", "-cf", archive, "."}, true);
    } else {
      archive = out_dir + "/root.tar.gz";
      run({"tar", "-C", "/", "--exclude-from=" + excl, "-czf", archive, "."}, true);
    }
    label = "live";
  }

  BackupInfo b;
  b.id = id;
  b.time = nowStamp();
  b.dest = dest;
  b.method = have_zstd ? "tar-zstd" : "tar-gz";
  b.size = 0;
  try {
    b.size = static_cast<int64_t>(fs::file_size(archive));
  } catch (...) {}
  b.checksum = sha256File(archive);
  b.verified = !b.checksum.empty();

  Json meta = Json::object();
  meta["id"] = Json::string(b.id);
  meta["time"] = Json::string(b.time);
  meta["dest"] = Json::string(b.dest);
  meta["method"] = Json::string(b.method);
  meta["size"] = Json::number(static_cast<double>(b.size));
  meta["checksum"] = Json::string(b.checksum);
  meta["archive"] = Json::string(fs::path(archive).filename().string());
  meta["label"] = Json::string(label);
  meta["hostname"] = Json::string(hostname());
  meta["kernel"] = Json::string(kernelRelease());
  atomicWrite(out_dir + "/meta.json", meta.dump());

  auto idx = loadIndex(dest);
  if (idx.type != Json::Type::Object) idx = Json::object();
  if (!idx.has("backups") || idx["backups"].type != Json::Type::Array)
    idx["backups"] = Json::array();
  idx["backups"].arr.push_back(meta);
  saveIndex(dest, idx);
  return b;
}

static BackupInfo fromMeta(const Json& m, const std::string& dest) {
  BackupInfo b;
  b.id = m.getString("id");
  b.time = m.getString("time");
  b.dest = m.getString("dest", dest);
  b.method = m.getString("method");
  b.size = m.getInt("size");
  b.checksum = m.getString("checksum");
  b.verified = !b.checksum.empty();
  return b;
}

std::vector<BackupInfo> listBackups(const Config& cfg, const std::string& dest_in) {
  std::string dest = dest_in.empty() ? cfg.backupPath() : dest_in;
  std::vector<BackupInfo> out;
  if (!isDir(dest)) return out;
  for (auto& ent : fs::directory_iterator(dest)) {
    if (!ent.is_directory()) continue;
    auto meta = ent.path() / "meta.json";
    if (!fs::is_regular_file(meta)) continue;
    try {
      auto j = Json::parse(readFile(meta.string()));
      out.push_back(fromMeta(j, dest));
    } catch (...) {}
  }
  std::sort(out.begin(), out.end(), [](auto& a, auto& b) { return a.time > b.time; });
  return out;
}

bool verifyBackup(const Config& cfg, const std::string& id, const std::string& dest_in) {
  (void)cfg;
  std::string dest = dest_in.empty() ? cfg.backupPath() : dest_in;
  auto dir = dest + "/" + id;
  auto meta_path = dir + "/meta.json";
  if (!isFile(meta_path)) throw Error("backup not found: " + id);
  auto meta = Json::parse(readFile(meta_path));
  auto arch_name = meta.getString("archive", "root.tar.zst");
  auto arch = dir + "/" + arch_name;
  if (!isFile(arch)) {
    arch = dir + "/root.tar.gz";
    if (!isFile(arch)) throw Error("archive missing for " + id);
  }
  auto expect = meta.getString("checksum");
  if (expect.empty()) return isFile(arch);
  auto got = sha256File(arch);
  if (got != expect) throw Error("checksum mismatch for " + id);
  return true;
}

void restoreBackup(const Config& cfg, const std::string& id,
                   const std::string& target, const std::string& dest_in) {
  (void)cfg;
  if (target.empty()) throw Error("restore target required");
  std::string dest = dest_in.empty() ? cfg.backupPath() : dest_in;
  verifyBackup(cfg, id, dest);
  auto dir = dest + "/" + id;
  auto meta = Json::parse(readFile(dir + "/meta.json"));
  auto arch_name = meta.getString("archive", "root.tar.zst");
  auto arch = dir + "/" + arch_name;
  if (!isFile(arch)) arch = dir + "/root.tar.gz";
  ensureDir(target);
  std::string method = meta.getString("method");
  if (method == "tar-zstd" || arch.find(".zst") != std::string::npos) {
    run({"tar", "-C", target, "-I", "zstd -d", "-xf", arch}, true);
  } else {
    run({"tar", "-C", target, "-xzf", arch}, true);
  }
  if (which("sync")) run({"sync"}, false);
}

void deleteBackup(const Config& cfg, const std::string& id, const std::string& dest_in) {
  (void)cfg;
  std::string dest = dest_in.empty() ? cfg.backupPath() : dest_in;
  auto dir = dest + "/" + id;
  if (!isDir(dir)) throw Error("backup not found: " + id);
  fs::remove_all(dir);
}

}
