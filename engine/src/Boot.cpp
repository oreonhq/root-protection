#include "orp/Boot.hpp"
#include "orp/Json.hpp"
#include "orp/Snap.hpp"
#include "orp/Util.hpp"
#include <filesystem>
#include <sstream>
#include <fstream>
#include <map>
#include <set>
#include <algorithm>
#include <cctype>
#include <cstring>
#include <unistd.h>

namespace fs = std::filesystem;
namespace orp {

static const char* RP_BLS = "/boot/root-protection/bls";
static const char* LIVE_ENTRIES = "/boot/loader/entries";
static const char* ENTRY_MAP = "/var/lib/root-protection/boot-entries.json";
static const char* OVERLAY_INIT = "/usr/libexec/root-protection/overlay-init";
static const char* FIX_GRUB = "/usr/libexec/root-protection/fix-grub-layout";

struct BlsEntry {
  std::string path;
  std::string title;
  std::string version;
  std::string linux_img;
  std::vector<std::string> initrds;
  std::string options;
};

static Json loadMap() {
  if (isFile(ENTRY_MAP)) {
    try { return Json::parse(readFile(ENTRY_MAP)); } catch (...) {}
  }
  return Json::object();
}

static void saveMap(const Json& j) {
  ensureDir(kStateDir);
  atomicWrite(ENTRY_MAP, j.dump());
}

static std::string entryTitle(int number, const std::string& description) {
  std::string d;
  for (char c : description) {
    if (c == '\n' || c == '\r' || c == '\t') c = ' ';
    if (c == '"' || c == '\'' || c == '$' || c == '\\' || c == '#') continue;
    d.push_back(c);
  }
  d = trim(d);
  if (!d.empty()) return "root-protection snap " + std::to_string(number) + " - " + d.substr(0, 40);
  return "root-protection snap " + std::to_string(number);
}

static BlsEntry parseBls(const std::string& path) {
  BlsEntry e;
  e.path = path;
  std::ifstream f(path);
  std::string line;
  while (std::getline(f, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    auto sp = line.find_first_of(" \t");
    if (sp == std::string::npos) continue;
    auto key = line.substr(0, sp);
    auto val = trim(line.substr(sp + 1));
    if (key == "title") e.title = val;
    else if (key == "version") e.version = val;
    else if (key == "linux") e.linux_img = val;
    else if (key == "initrd") { if (!val.empty()) e.initrds.push_back(val); }
    else if (key == "options") e.options = val;
  }
  return e;
}

static bool isRpBls(const BlsEntry& e) {
  std::string blob = e.title + " " + e.linux_img + " " + e.options;
  for (auto& c : blob) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return blob.find("root-protection") != std::string::npos || blob.find("rp.snap=") != std::string::npos;
}

static std::string baseName(const std::string& p) {
  auto s = p.rfind('/');
  return s == std::string::npos ? p : p.substr(s + 1);
}

static std::string kernelVersionOf(const BlsEntry& e) {
  if (!e.version.empty()) return e.version;
  auto b = baseName(e.linux_img);
  if (b.rfind("vmlinuz-", 0) == 0) return b.substr(8);
  return b;
}

static bool kernelPresent(const BlsEntry& e) {
  auto b = baseName(e.linux_img);
  return !b.empty() && isFile(std::string("/boot/") + b);
}

static std::vector<BlsEntry> liveEntries() {
  std::vector<BlsEntry> out;
  if (!isDir(LIVE_ENTRIES)) return out;
  std::vector<std::string> files;
  for (auto& ent : fs::directory_iterator(LIVE_ENTRIES)) {
    if (!ent.is_regular_file()) continue;
    auto p = ent.path().string();
    if (p.size() < 5 || p.substr(p.size() - 5) != ".conf") continue;
    files.push_back(p);
  }
  std::sort(files.begin(), files.end(), [](const std::string& a, const std::string& b) {
    return strverscmp(a.c_str(), b.c_str()) > 0;
  });
  for (auto& p : files) {
    auto e = parseBls(p);
    if (e.linux_img.empty() || isRpBls(e)) continue;
    out.push_back(std::move(e));
  }
  return out;
}

static BlsEntry pickLiveEntry(const Config& cfg, int id) {
  auto entries = liveEntries();
  if (entries.empty()) throw Error("no live BLS entry found under /boot/loader/entries");
  auto store = cfg.storePath();
  auto root = snapFs(store, id);
  std::string snap_kernel;
  try { snap_kernel = readInfo(store, id).kernel; } catch (...) {}
  std::string running = kernelRelease();

  auto hasModules = [&](const std::string& ver) {
    return isDir(root + "/usr/lib/modules/" + ver) || isDir(root + "/lib/modules/" + ver);
  };
  auto usable = [&](const BlsEntry& e) {
    auto v = kernelVersionOf(e);
    return kernelPresent(e) && v.find("rescue") == std::string::npos;
  };
  auto find = [&](const std::string& ver, bool need_modules) -> const BlsEntry* {
    for (auto& e : entries) {
      if (!usable(e)) continue;
      auto v = kernelVersionOf(e);
      if (!ver.empty() && v != ver) continue;
      if (need_modules && !hasModules(v)) continue;
      return &e;
    }
    return nullptr;
  };
  const BlsEntry* pick = nullptr;
  if (!snap_kernel.empty()) pick = find(snap_kernel, true);
  if (!pick) pick = find(running, true);
  if (!pick) pick = find("", true);
  if (!pick) pick = find(running, false);
  if (!pick) pick = find("", false);
  if (!pick) pick = &entries.front();
  return *pick;
}

static std::string stripRpArgs(const std::string& options) {
  std::istringstream ss(options);
  std::string tok, out;
  while (ss >> tok) {
    if (tok.rfind("init=", 0) == 0) continue;
    if (tok.rfind("rp.snap=", 0) == 0) continue;
    if (tok.rfind("rp.store=", 0) == 0) continue;
    if (tok.rfind("root-protection.snap=", 0) == 0) continue;
    if (tok.rfind("rd.orp.snapshot=", 0) == 0) continue;
    if (tok.rfind("rd.orp.store=", 0) == 0) continue;
    if (!out.empty()) out += " ";
    out += tok;
  }
  return out;
}

static std::string blsPath(int number) {
  return std::string(RP_BLS) + "/rp-snap-" + std::to_string(number) + ".conf";
}

static bool writeSnapBls(const Config& cfg, int number, const std::string& title, std::string* out_path) {
  auto live = pickLiveEntry(cfg, number);
  auto store = cfg.storePath();
  auto opts = stripRpArgs(live.options);
  opts += std::string(" init=") + OVERLAY_INIT + " rp.snap=" + std::to_string(number)
          + " rd.orp.snapshot=" + std::to_string(number);
  if (store != kDefaultSnapDir && store.find_first_of(" \t\"'") == std::string::npos)
    opts += " rp.store=" + store + " rd.orp.store=" + store;
  ensureDir(RP_BLS);
  auto path = blsPath(number);
  std::ostringstream o;
  o << "title " << title << "\n";
  o << "version " << kernelVersionOf(live) << "\n";
  o << "linux " << live.linux_img << "\n";
  for (auto& i : live.initrds) o << "initrd " << i << "\n";
  o << "options " << trim(opts) << "\n";
  if (out_path) *out_path = path;
  if (isFile(path)) {
    try { if (readFile(path) == o.str()) return false; } catch (...) {}
  }
  atomicWrite(path, o.str());
  return true;
}

static std::string fallbackGrubCfg() {
  if (isDir("/boot/grub2") || isFile("/boot/grub2/grub.cfg")) return "/boot/grub2/grub.cfg";
  if (isDir("/boot/grub")) return "/boot/grub/grub.cfg";
  return "/boot/grub2/grub.cfg";
}

void regenerateGrubConfig() {
  if (isFile(FIX_GRUB)) {
    auto r = run({"bash", FIX_GRUB, "mkconfig"}, false);
    if (r.code != 0) throw Error("grub config refresh failed: " + trim(r.err));
    return;
  }
  CmdResult r;
  if (which("grub2-mkconfig")) r = run({"grub2-mkconfig", "-o", fallbackGrubCfg()}, false);
  else if (which("grub-mkconfig")) r = run({"grub-mkconfig", "-o", isDir("/boot/grub") ? "/boot/grub/grub.cfg" : fallbackGrubCfg()}, false);
  else return;
  if (r.code != 0) throw Error("grub-mkconfig failed: " + trim(r.err));
}

static void removeEntryFiles(int id) {
  std::error_code ec;
  fs::remove(blsPath(id), ec);
}

void deleteEntryForSnapshot(const Config& cfg, int id) {
  (void)cfg;
  auto amap = loadMap();
  amap.obj.erase(std::to_string(id));
  removeEntryFiles(id);
  saveMap(amap);
}

static bool syncOne(const Config& cfg, int id, const std::string& description) {
  std::string desc = description;
  if (desc.empty()) {
    try { desc = readInfo(cfg.storePath(), id).description; } catch (...) {}
  }
  auto title = entryTitle(id, desc);
  std::string path;
  bool changed = writeSnapBls(cfg, id, title, &path);
  auto amap = loadMap();
  Json row = Json::object();
  row["boot_id"] = Json::string(fs::path(path).filename().string());
  row["path"] = Json::string(path);
  row["title"] = Json::string(title);
  row["profile"] = Json::string("hardlink");
  amap[std::to_string(id)] = row;
  saveMap(amap);
  return changed;
}

void syncEntryForSnapshot(const Config& cfg, int id, const std::string& description) {
  syncOne(cfg, id, description);
  regenerateGrubConfig();
}

int syncAllBootEntries(const Config& cfg) {
  auto snaps = listSnapshots(cfg);
  std::set<int> wanted;
  for (auto& s : snaps) wanted.insert(s.id);
  bool dirty = false;

  auto amap = loadMap();
  std::vector<int> stale;
  for (auto& [key, row] : amap.obj) {
    try {
      int num = std::stoi(key);
      if (!wanted.count(num)) stale.push_back(num);
    } catch (...) {}
  }
  if (isDir(RP_BLS)) {
    for (auto& ent : fs::directory_iterator(RP_BLS)) {
      auto name = ent.path().filename().string();
      if (name.rfind("rp-snap-", 0) != 0 || name.size() < 14 || name.substr(name.size() - 5) != ".conf") continue;
      try {
        int num = std::stoi(name.substr(8, name.size() - 13));
        if (!wanted.count(num)) stale.push_back(num);
      } catch (...) {}
    }
  }
  for (int num : stale) {
    deleteEntryForSnapshot(cfg, num);
    dirty = true;
  }

  int added = 0;
  amap = loadMap();
  for (auto& s : snaps) {
    bool is_new = !amap.has(std::to_string(s.id)) || !isFile(blsPath(s.id));
    if (syncOne(cfg, s.id, s.description)) dirty = true;
    if (is_new) ++added;
  }
  if (dirty) regenerateGrubConfig();
  return added;
}

std::string rollbackBoot(const Config& cfg, int id) {
  auto store = cfg.storePath();
  if (!isDir(snapFs(store, id))) throw Error("snapshot #" + std::to_string(id) + " tree missing");
  syncEntryForSnapshot(cfg, id);
  std::string title;
  try { title = entryTitle(id, readInfo(store, id).description); } catch (...) { title = entryTitle(id, ""); }
  return "boot entry ready for snapshot #" + std::to_string(id) + ".\n"
         "reboot, open the GRUB menu (hold Shift on BIOS or press Esc on UEFI if it is hidden),\n"
         "go to 'root-protection snapshots' and pick '" + title + "'.\n"
         "that boot is a tmpfs overlay on the snapshot tree. it is not permanent.\n"
         "see: root-protection rollback " + std::to_string(id) + " --merge";
}

std::string rollbackMerge(Config& cfg, int id) {
  restoreTree(cfg, id, "/");
  return "restored live root from snapshot #" + std::to_string(id) + ".\n"
         "reboot now so running processes pick up the restored files.\n"
         "run: root-protection prune after reboot if needed";
}

}
