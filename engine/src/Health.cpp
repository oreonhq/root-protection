#include "orp/Health.hpp"
#include "orp/Util.hpp"
#include <sys/statvfs.h>
#include <sstream>
#include <iomanip>

namespace orp {

DiskHealth checkHealth(const Config& cfg) {
  DiskHealth h;
  auto store = cfg.storePath();
  try { ensureDir(store); } catch (...) {}
  struct statvfs st{};
  if (statvfs(store.c_str(), &st) != 0) {
    h.level = "crit";
    h.message = "cannot read snapshot filesystem";
    return h;
  }
  h.total = static_cast<int64_t>(st.f_blocks) * static_cast<int64_t>(st.f_frsize);
  h.free = static_cast<int64_t>(st.f_bavail) * static_cast<int64_t>(st.f_frsize);
  if (h.total <= 0) {
    h.level = "crit";
    h.message = "snapshot filesystem reports zero size";
    return h;
  }
  h.used_percent = (1.0 - (static_cast<double>(h.free) / static_cast<double>(h.total))) * 100.0;
  std::ostringstream msg;
  msg << std::fixed << std::setprecision(1)
      << "snapshot disk used=" << h.used_percent << "% ("
      << h.free << " bytes free of " << h.total << ")";
  h.message = msg.str();
  if (h.used_percent >= cfg.crit_data_percent) h.level = "crit";
  else if (h.used_percent >= cfg.warn_data_percent) h.level = "warn";
  else h.level = "ok";
  return h;
}

void assertCanCreate(const Config& cfg) {
  auto h = checkHealth(cfg);
  if (h.level == "crit" && cfg.refuse_create_on_crit) {
    throw Error("refusing new snapshot, disk critical (" + h.message +
                "). free space or raise health.crit_data_percent in config");
  }
}

}
