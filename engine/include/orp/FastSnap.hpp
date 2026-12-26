#pragma once
#include <atomic>
#include <cstdint>
#include <string>
#include <sys/types.h>
#include <vector>

namespace orp {

struct FastSnapResult {
  int64_t size_logical = 0;
  int64_t size_unique = 0;
  int changed = 0;
  int64_t files_total = 0;
  int64_t files_linked = 0;
  int64_t dirs_created = 0;
  int64_t symlinks_created = 0;
  int64_t specials_created = 0;
};

void requestSnapCancel();
void resetSnapCancel();
bool isSnapCancelled();

class ExcludeMatcher {
public:
  explicit ExcludeMatcher(const std::vector<std::string>& patterns);

  bool isExcluded(const std::string& relPath, bool isDir) const;
  bool childrenExcluded(const std::string& dirRelPath) const;

private:
  struct Rule {
    std::string pattern;
    bool anchored = false;
    bool dir_only = false;
    bool has_glob = false;
    bool has_slash = false;
  };
  std::vector<Rule> rules_;
  std::vector<std::string> exact_paths_;
  std::vector<std::string> children_of_;
};

FastSnapResult createHardlinkTree(
    const std::string& src_root,
    const std::string& dst_root,
    const std::string& prev_root,
    const ExcludeMatcher& excludes,
    int num_threads = 0,
    const std::atomic<bool>* cancel = nullptr,
    pid_t watch_pid = 0);

}
