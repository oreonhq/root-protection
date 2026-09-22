#include "orp/Detect.hpp"
#include "orp/Config.hpp"
#include "orp/Guard.hpp"
#include "orp/Util.hpp"
#include <fstream>
#include <sstream>

namespace orp {

static bool overlayOk() {
  try {
    auto txt = readFile("/proc/filesystems");
    if (txt.find("overlay") != std::string::npos) return true;
  } catch (...) {}
  if (which("modprobe")) {
    run({"modprobe", "overlay"}, false);
    try {
      auto txt = readFile("/proc/filesystems");
      return txt.find("overlay") != std::string::npos;
    } catch (...) {}
  }
  return false;
}

static bool findmnt(const std::string& target, std::string& fstype, std::string& source) {
  if (!which("findmnt")) return false;
  auto out = runOut({"findmnt", "-n", "-o", "FSTYPE,SOURCE", "-T", target}, false);
  if (out.empty()) return false;
  std::istringstream ss(out);
  ss >> fstype >> source;
  return !fstype.empty();
}

RootLayout detectLayout() {
  RootLayout L;
  L.rsync = which("rsync");
  L.overlay = overlayOk();
  if (!L.rsync) L.issues.push_back("rsync is not installed");
  if (!L.overlay) L.warnings.push_back("overlayfs not available, snapshot GRUB boots will fail");

  if (!findmnt("/", L.fstype, L.source)) {
    L.issues.push_back("cannot resolve mount for /");
    return L;
  }
  L.btrfs = (L.fstype == "btrfs");
  if (L.fstype != "ext4" && L.fstype != "xfs" && L.fstype != "btrfs" && L.fstype != "ext3") {
    L.warnings.push_back("root fstype is " + L.fstype + "; hardlink snaps may still work");
  }

  std::string bfs, bsrc;
  if (findmnt("/boot", bfs, bsrc)) {
    L.boot_source = bsrc;
    if (bsrc == L.source)
      L.warnings.push_back("/boot is on the root filesystem (supported); a merge rollback also rewrites /boot");
  }

  if (which("dnf5")) {
    const char* conf = "/etc/dnf/libdnf5-plugins/actions.conf";
    if (!isFile(conf)) {
      L.warnings.push_back("libdnf5-plugin-actions is not installed; dnf5 transactions take no snapshots");
    } else {
      try {
        auto txt = readFile(conf);
        std::string squeezed;
        for (char c : txt) if (c != ' ' && c != '\t') squeezed.push_back(c);
        if (squeezed.find("\nenabled=0") != std::string::npos || squeezed.find("\nenabled=false") != std::string::npos)
          L.warnings.push_back("libdnf5 actions plugin is disabled in " + std::string(conf) + "; dnf5 transactions take no snapshots");
      } catch (...) {}
    }
    if (!isFile("/etc/dnf/libdnf5-plugins/actions.d/root-protection.actions"))
      L.warnings.push_back("/etc/dnf/libdnf5-plugins/actions.d/root-protection.actions missing; dnf5 transactions take no snapshots");
  }

  std::string hfs, hsrc;
  if (findmnt("/home", hfs, hsrc)) {
    if (hsrc == L.source)
      L.warnings.push_back("/home is on root. snaps will include home data");
  }
  return L;
}

std::string doctorText(const RootLayout* layout) {
  RootLayout owned;
  const RootLayout* L = layout;
  if (!L) { owned = detectLayout(); L = &owned; }
  std::ostringstream o;
  o << "root-protection doctor\n";
  o << "======================\n\n";
  o << "root fstype : " << (L->fstype.empty() ? "?" : L->fstype) << "\n";
  o << "root source : " << (L->source.empty() ? "?" : L->source) << "\n";
  o << "boot source : " << (L->boot_source.empty() ? "?" : L->boot_source) << "\n";
  o << "rsync       : " << (L->rsync ? "found" : "MISSING") << "\n";
  o << "overlayfs   : " << (L->overlay ? "yes" : "no") << "\n";
  o << "btrfs path  : " << (L->btrfs ? "available" : "n/a (using hardlink engine)") << "\n\n";

  Config gcfg = Config::load();
  o << "guard\n-----\n";
  o << "guard        : " << (gcfg.guard_enabled ? "on" : "off") << "\n";
  o << "protected    : " << (gcfg.guard_protected_paths.empty()
                                 ? defaultProtectedPaths().size()
                                 : gcfg.guard_protected_paths.size())
    << " paths\n";
  {
    long rem = 0;
    if (guardBypassActive(&rem)) o << "bypass       : ACTIVE (" << rem << "s left)\n";
  }
  bool wrapdir = isDir("/usr/libexec/root-protection/bin");
  const char* penv = getenv("PATH");
  std::string pathEnv = penv ? penv : "";
  bool inPath = pathEnv.find("/usr/libexec/root-protection/bin") != std::string::npos;
  bool sudoers = isFile("/etc/sudoers.d/root-protection");
  bool profd = isFile("/etc/profile.d/root-protection-guard.sh");
  bool dracutMod = isDir("/usr/lib/dracut/modules.d/90root-protection");
  o << "wrapper dir  : " << (wrapdir ? "installed" : "MISSING") << "\n";
  o << "sudo coverage: " << (sudoers ? "secure_path drop-in present" : "MISSING (/etc/sudoers.d/root-protection)") << "\n";
  o << "shell PATH   : " << (profd ? "profile.d injects wrapper dir" : "profile.d script MISSING") << "\n";
  o << "dracut module: " << (dracutMod ? "installed (snapshot boots even if live /usr is gone)" : "not installed") << "\n";
  o << "coverage gaps:\n";
  if (!gcfg.guard_enabled)
    o << "  - guard is OFF: set [guard] enabled=true (root-protection set guard.enabled=true)\n";
  if (wrapdir && !inPath)
    o << "  - wrapper dir not on this shell's PATH (log out/in, or this is a non-login shell)\n";
  if (!sudoers)
    o << "  - sudo not covered: `sudo rm -rf /usr` would bypass the guard\n";
  o << "  - inherent: the guard is userspace. A root process calling an absolute\n"
       "    path (/usr/bin/rm), pkexec/run0 (fixed PATH), a raw syscall, or busybox\n"
       "    is NOT intercepted. The snapshot/overlay layer is the real backstop.\n";
  o << "\n";

  if (L->ok()) o << "RESULT: OK (layout can run root-protection)\n";
  else {
    o << "RESULT: FAIL\n";
    for (auto& i : L->issues) o << "  - " << i << "\n";
  }
  if (!L->warnings.empty()) {
    o << "\nwarnings:\n";
    for (auto& w : L->warnings) o << "  - " << w << "\n";
  }
  return o.str();
}

}
