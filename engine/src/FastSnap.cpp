#include "orp/FastSnap.hpp"
#include "orp/Util.hpp"
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <csignal>
#include <cstring>
#include <deque>
#include <dirent.h>
#include <fcntl.h>
#include <mutex>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <sys/xattr.h>
#include <thread>
#include <unistd.h>
#include <unordered_map>

namespace orp {

namespace {

volatile sig_atomic_t g_snap_cancel = 0;

constexpr off_t kCopyChunkBytes = 4 * 1024 * 1024;
constexpr off_t kFadviseThreshold = 64 * 1024;
constexpr off_t kLargeFileBytes = 16 * 1024 * 1024;

void lowerWorkerPriority() {
  int cur = getpriority(PRIO_PROCESS, 0);
  if (cur < 10) {
    setpriority(PRIO_PROCESS, 0, 10);
  }
#ifdef SYS_ioprio_set
  constexpr int kIoprioWhoProcess = 1;
  constexpr int kIoprioClassBe = 2;
  constexpr int kIoprioVal = (kIoprioClassBe << 13) | 7;
  syscall(SYS_ioprio_set, kIoprioWhoProcess, 0, kIoprioVal);
#endif
}

bool pidExited(pid_t pid) {
  if (pid <= 1) return false;
  if (kill(pid, 0) == 0) return false;
  return errno == ESRCH;
}

bool globMatchImpl(const char* pat, const char* str) {
  while (*pat) {
    if (pat[0] == '*' && pat[1] == '*') {
      while (pat[0] == '*') ++pat;
      if (*pat == '\0') return true;
      for (const char* s = str; ; ++s) {
        if (globMatchImpl(pat, s)) return true;
        if (*s == '\0') break;
      }
      return false;
    }
    if (*pat == '*') {
      ++pat;
      for (const char* s = str; ; ++s) {
        if (globMatchImpl(pat, s)) return true;
        if (*s == '\0' || *s == '/') break;
      }
      return false;
    }
    if (*pat == '?') {
      if (*str == '\0' || *str == '/') return false;
      ++pat;
      ++str;
      continue;
    }
    if (*pat != *str) return false;
    ++pat;
    ++str;
  }
  return *str == '\0';
}

bool hasGlobChar(const std::string& s) {
  return s.find('*') != std::string::npos || s.find('?') != std::string::npos;
}

bool timesEqual(const struct timespec& a, const struct timespec& b) {
  return a.tv_sec == b.tv_sec && a.tv_nsec == b.tv_nsec;
}


void copyXattrsFd(int in_fd, int out_fd, std::vector<char>& list_buf, std::vector<char>& val_buf) {
  ssize_t list_len = flistxattr(in_fd, list_buf.data(), list_buf.size());
  if (list_len < 0) {
    if (errno == ERANGE) {
      list_len = flistxattr(in_fd, nullptr, 0);
      if (list_len <= 0) return;
      list_buf.resize(static_cast<size_t>(list_len) + 64);
      list_len = flistxattr(in_fd, list_buf.data(), list_buf.size());
      if (list_len <= 0) return;
    } else {
      return;
    }
  }
  if (list_len == 0) return;

  const char* p = list_buf.data();
  const char* end = p + list_len;
  while (p < end) {
    size_t nlen = std::strlen(p);
    if (nlen > 0) {
      ssize_t vlen = fgetxattr(in_fd, p, val_buf.data(), val_buf.size());
      if (vlen < 0 && errno == ERANGE) {
        vlen = fgetxattr(in_fd, p, nullptr, 0);
        if (vlen >= 0) {
          val_buf.resize(static_cast<size_t>(vlen) + 64);
          vlen = fgetxattr(in_fd, p, val_buf.data(), val_buf.size());
        }
      }
      if (vlen >= 0) {
        fsetxattr(out_fd, p, val_buf.data(), static_cast<size_t>(vlen), 0);
      }
    }
    p += nlen + 1;
  }
}


struct XattrEntry {
  std::string name;
  std::string value;
};

bool readXattrsFd(int fd, std::vector<XattrEntry>& out) {
  out.clear();
  ssize_t list_len = flistxattr(fd, nullptr, 0);
  if (list_len < 0) return errno == ENOTSUP;
  if (list_len == 0) return true;
  std::vector<char> list(static_cast<size_t>(list_len));
  list_len = flistxattr(fd, list.data(), list.size());
  if (list_len < 0) return false;
  const char* p = list.data();
  const char* end = p + list_len;
  while (p < end) {
    size_t nlen = std::strlen(p);
    if (nlen > 0) {
      XattrEntry e;
      e.name.assign(p, nlen);
      ssize_t vlen = fgetxattr(fd, p, nullptr, 0);
      if (vlen < 0) return false;
      e.value.resize(static_cast<size_t>(vlen));
      if (vlen > 0) {
        vlen = fgetxattr(fd, p, e.value.data(), e.value.size());
        if (vlen < 0) return false;
        e.value.resize(static_cast<size_t>(vlen));
      }
      out.push_back(std::move(e));
    }
    p += nlen + 1;
  }
  std::sort(out.begin(), out.end(), [](const XattrEntry& a, const XattrEntry& b) { return a.name < b.name; });
  return true;
}

bool xattrsEqualFd(int a, int b) {
  std::vector<XattrEntry> xa, xb;
  if (!readXattrsFd(a, xa) || !readXattrsFd(b, xb)) return false;
  if (xa.size() != xb.size()) return false;
  for (size_t i = 0; i < xa.size(); ++i) {
    if (xa[i].name != xb[i].name || xa[i].value != xb[i].value) return false;
  }
  return true;
}

template <typename CancelFn>
void copyFileContents(int in_fd, int out_fd, off_t size, std::vector<char>& io_buf, bool low_priority, CancelFn&& is_cancelled) {
  if (size <= 0) return;
  if (size >= kFadviseThreshold) {
    posix_fadvise(in_fd, 0, 0, POSIX_FADV_SEQUENTIAL);
  }
  off_t remaining = size;
  off_t written_total = 0;
  bool use_cfr = true;
  while (remaining > 0) {
    if (is_cancelled()) throw Error("snapshot cancelled");
    if (use_cfr) {
      size_t chunk = static_cast<size_t>(std::min<off_t>(remaining, kCopyChunkBytes));
      ssize_t n = copy_file_range(in_fd, nullptr, out_fd, nullptr, chunk, 0);
      if (n > 0) {
        if (low_priority && size >= kCopyChunkBytes) {
          sync_file_range(out_fd, written_total, n, SYNC_FILE_RANGE_WRITE);
        }
        written_total += n;
        remaining -= n;
        continue;
      }
      if (n == 0) break;
      if (errno == EINTR) {
        if (is_cancelled()) throw Error("snapshot cancelled");
        continue;
      }
      if (errno == EXDEV || errno == ENOSYS || errno == EOPNOTSUPP || errno == EINVAL) {
        use_cfr = false;
      } else {
        throw Error(std::string("copy_file_range failed: ") + std::strerror(errno));
      }
    }
    ssize_t r = read(in_fd, io_buf.data(), io_buf.size());
    if (r < 0) {
      if (errno == EINTR) {
        if (is_cancelled()) throw Error("snapshot cancelled");
        continue;
      }
      throw Error(std::string("read failed: ") + std::strerror(errno));
    }
    if (r == 0) break;
    ssize_t off = 0;
    while (off < r) {
      if (is_cancelled()) throw Error("snapshot cancelled");
      ssize_t w = write(out_fd, io_buf.data() + off, static_cast<size_t>(r - off));
      if (w < 0) {
        if (errno == EINTR) {
          if (is_cancelled()) throw Error("snapshot cancelled");
          continue;
        }
        throw Error(std::string("write failed: ") + std::strerror(errno));
      }
      off += w;
    }
    if (low_priority && size >= kCopyChunkBytes && (written_total / kCopyChunkBytes) != ((written_total + r) / kCopyChunkBytes)) {
      sync_file_range(out_fd, 0, written_total + r, SYNC_FILE_RANGE_WRITE);
    }
    written_total += r;
    remaining -= r;
  }
  const off_t drop_after = low_priority ? kFadviseThreshold : kLargeFileBytes;
  if (size >= drop_after) {
    posix_fadvise(in_fd, 0, 0, POSIX_FADV_DONTNEED);
    posix_fadvise(out_fd, 0, 0, POSIX_FADV_DONTNEED);
  }
}

std::string stripTrailingSlashes(std::string p) {
  while (p.size() > 1 && p.back() == '/') p.pop_back();
  return p;
}

}

void requestSnapCancel() {
  g_snap_cancel = 1;
}

void resetSnapCancel() {
  g_snap_cancel = 0;
}

bool isSnapCancelled() {
  return g_snap_cancel != 0;
}

namespace {

std::string literalDirPrefix(const std::string& pat) {
  size_t g = pat.find_first_of("*?");
  if (g == std::string::npos) return pat;
  std::string lit = pat.substr(0, g);
  auto slash = lit.rfind('/');
  if (slash == std::string::npos) return "";
  if (slash == 0) return "/";
  return lit.substr(0, slash);
}

bool pathsRelated(const std::string& a, const std::string& b) {
  if (a.empty() || a == "/" || b.empty() || b == "/") return true;
  if (a == b) return true;
  if (a.size() > b.size() && a.compare(0, b.size(), b) == 0 && a[b.size()] == '/') return true;
  if (b.size() > a.size() && b.compare(0, a.size(), a) == 0 && b[a.size()] == '/') return true;
  return false;
}

}

ExcludeMatcher::ExcludeMatcher(const std::vector<std::string>& patterns) {
  for (auto raw : patterns) {
    auto p = trim(raw);
    if (p.empty() || p[0] == '#') continue;

    bool dir_only = false;
    if (p.size() > 1 && p.back() == '/') {
      dir_only = true;
      p.pop_back();
    }

    if (p.size() > 2 && p[0] == '/' && p.substr(p.size() - 2) == "/*" &&
        !hasGlobChar(p.substr(0, p.size() - 2))) {
      children_of_.push_back(p.substr(0, p.size() - 2));
    } else if (p.size() > 3 && p[0] == '/' && p.substr(p.size() - 3) == "/**" &&
               !hasGlobChar(p.substr(0, p.size() - 3))) {
      children_of_.push_back(p.substr(0, p.size() - 3));
    }

    Rule r;
    r.pattern = p;
    r.dir_only = dir_only;
    r.anchored = (!p.empty() && p[0] == '/');
    r.has_glob = hasGlobChar(p);
    r.has_slash = (p.find('/') != std::string::npos);
    r.anywhere = !r.anchored && !r.has_slash;
    if (r.anchored) {
      r.prefix = literalDirPrefix(p);
    } else if (!r.anywhere) {
      r.prefix = literalDirPrefix("/" + p);
      if (r.prefix.empty()) r.anywhere = true;
    }

    if (r.anchored && !r.has_glob && !r.dir_only) {
      exact_paths_.push_back(p);
    } else {
      rules_.push_back(std::move(r));
    }
  }
}

bool ExcludeMatcher::childrenExcluded(const std::string& dirRelPath) const {
  for (const auto& c : children_of_) {
    if (dirRelPath == c) return true;
  }
  return false;
}

ExcludeMatcher::Scope ExcludeMatcher::scopeForDir(const std::string& dirRelPath) const {
  Scope scope;
  for (uint32_t i = 0; i < exact_paths_.size(); ++i) {
    if (pathsRelated(dirRelPath, exact_paths_[i])) scope.exact.push_back(i);
  }
  for (uint32_t i = 0; i < rules_.size(); ++i) {
    const Rule& r = rules_[i];
    if (r.anywhere || pathsRelated(dirRelPath, r.prefix)) scope.rules.push_back(i);
  }
  return scope;
}

bool ExcludeMatcher::isExcluded(const std::string& relPath, bool isDir) const {
  return isExcluded(relPath, isDir, scopeForDir(relPath));
}

bool ExcludeMatcher::isExcluded(const std::string& relPath, bool isDir, const Scope& scope) const {
  for (uint32_t i : scope.exact) {
    const auto& ex = exact_paths_[i];
    if (relPath == ex) return true;
    if (relPath.size() > ex.size() && relPath[ex.size()] == '/' &&
        relPath.compare(0, ex.size(), ex) == 0) {
      return true;
    }
  }

  const char* base = relPath.c_str();
  auto slash = relPath.rfind('/');
  if (slash != std::string::npos) base = relPath.c_str() + slash + 1;

  for (uint32_t i : scope.rules) {
    const auto& r = rules_[i];
    if (r.dir_only && !isDir) continue;
    if (r.anchored) {
      if (globMatchImpl(r.pattern.c_str(), relPath.c_str())) return true;
    } else if (!r.has_slash) {
      if (globMatchImpl(r.pattern.c_str(), base)) return true;
    } else {
      std::string relNoLead = (!relPath.empty() && relPath[0] == '/') ? relPath.substr(1) : relPath;
      if (globMatchImpl(r.pattern.c_str(), relNoLead.c_str())) return true;
    }
  }
  return false;
}

FastSnapResult createHardlinkTree(
    const std::string& src_root,
    const std::string& dst_root,
    const std::string& prev_root,
    const ExcludeMatcher& excludes,
    int num_threads,
    const std::atomic<bool>* cancel,
    pid_t watch_pid) {
  FastSnapOptions opt;
  opt.num_threads = num_threads;
  opt.cancel = cancel;
  opt.watch_pid = watch_pid;
  return createHardlinkTree(src_root, dst_root, prev_root, excludes, opt);
}

FastSnapResult createHardlinkTree(
    const std::string& src_root_in,
    const std::string& dst_root_in,
    const std::string& prev_root_in,
    const ExcludeMatcher& excludes,
    const FastSnapOptions& opt) {
  int num_threads = opt.num_threads;
  const std::atomic<bool>* cancel = opt.cancel;
  pid_t watch_pid = opt.watch_pid;
  const bool low_priority = opt.low_priority;

  std::string src_root = stripTrailingSlashes(src_root_in);
  std::string dst_root = stripTrailingSlashes(dst_root_in);
  std::string prev_root = prev_root_in.empty() ? "" : stripTrailingSlashes(prev_root_in);

  auto isCancelled = [&]() -> bool {
    if (isSnapCancelled()) return true;
    if (cancel && cancel->load(std::memory_order_acquire)) return true;
    if (watch_pid > 1 && pidExited(watch_pid)) return true;
    return false;
  };

  if (isCancelled()) throw Error("snapshot cancelled");

  struct stat root_st{};
  if (lstat(src_root.c_str(), &root_st) != 0) {
    throw Error("cannot stat source root " + src_root + ": " + std::strerror(errno));
  }
  const dev_t root_dev = root_st.st_dev;

  ensureDir(dst_root, 0755);

  bool has_prev_root = !prev_root.empty() && isDir(prev_root);
  if (num_threads <= 0) {
    unsigned hw = std::thread::hardware_concurrency();
    if (low_priority) {
      num_threads = has_prev_root ? static_cast<int>(std::clamp<unsigned>(hw ? hw : 2, 2, 4)) : 2;
    } else {
      num_threads = static_cast<int>(std::clamp<unsigned>(hw ? hw : 4, 4, 8));
    }
  }

  struct DirTask {
    std::string rel;
    bool has_prev;
  };

  std::mutex q_mtx;
  std::condition_variable q_cv;
  std::deque<DirTask> queue;
  std::atomic<int64_t> active_tasks{1};
  std::atomic<bool> aborted{false};
  std::mutex err_mtx;
  std::string first_error;

  std::mutex hardlink_mtx;
  std::unordered_map<ino_t, std::string> seen_inodes;

  std::atomic<int64_t> size_logical{0};
  std::atomic<int64_t> size_unique{0};
  std::atomic<int64_t> changed{0};
  std::atomic<int64_t> files_total{0};
  std::atomic<int64_t> files_linked{0};
  std::atomic<int64_t> dirs_created{0};
  std::atomic<int64_t> symlinks_created{0};
  std::atomic<int64_t> specials_created{0};

  queue.push_back({"", has_prev_root});

  auto joinPath = [](const std::string& base, const std::string& rel) -> std::string {
    if (rel.empty()) return base;
    if (base == "/") return rel;
    return base + rel;
  };

  auto fail = [&](const std::string& msg) {
    std::lock_guard<std::mutex> lk(err_mtx);
    if (first_error.empty()) first_error = msg;
    aborted.store(true, std::memory_order_release);
    q_cv.notify_all();
  };

  auto checkAbort = [&]() -> bool {
    if (aborted.load(std::memory_order_acquire)) return true;
    if (isCancelled()) {
      fail("snapshot cancelled");
      return true;
    }
    return false;
  };

  auto worker = [&]() {
    if (low_priority) lowerWorkerPriority();

    std::vector<char> io_buf(256 * 1024);
    std::vector<char> xattr_list(4096);
    std::vector<char> xattr_val(4096);
    std::vector<char> link_buf(4096);

    while (true) {
      DirTask task;
      {
        std::unique_lock<std::mutex> lk(q_mtx);
        while (queue.empty() && active_tasks.load(std::memory_order_acquire) > 0 &&
               !aborted.load(std::memory_order_acquire)) {
          if (isCancelled()) {
            fail("snapshot cancelled");
            return;
          }
          q_cv.wait_for(lk, std::chrono::milliseconds(50));
        }
        if (checkAbort()) return;
        if (queue.empty()) {
          if (active_tasks.load(std::memory_order_acquire) == 0) return;
          continue;
        }
        task = std::move(queue.back());
        queue.pop_back();
      }

      try {
        if (checkAbort()) {
          if (active_tasks.fetch_sub(1, std::memory_order_acq_rel) == 1) q_cv.notify_all();
          return;
        }

        std::string src_dir = joinPath(src_root, task.rel);
        std::string dst_dir = joinPath(dst_root, task.rel);
        std::string prev_dir = task.has_prev ? joinPath(prev_root, task.rel) : "";

        int src_fd = open(src_dir.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (src_fd < 0) {
          if (errno != ENOENT && errno != ENOTDIR) {
            fail("open source dir " + src_dir + ": " + std::strerror(errno));
          }
          if (active_tasks.fetch_sub(1, std::memory_order_acq_rel) == 1) q_cv.notify_all();
          continue;
        }

        struct stat dir_st{};
        if (fstat(src_fd, &dir_st) != 0) {
          close(src_fd);
          if (active_tasks.fetch_sub(1, std::memory_order_acq_rel) == 1) q_cv.notify_all();
          continue;
        }

        int dst_fd = open(dst_dir.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (dst_fd < 0) {
          close(src_fd);
          fail("open dest dir " + dst_dir + ": " + std::strerror(errno));
          if (active_tasks.fetch_sub(1, std::memory_order_acq_rel) == 1) q_cv.notify_all();
          continue;
        }

        int prev_fd = -1;
        if (task.has_prev) {
          prev_fd = open(prev_dir.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        }

        DIR* d = fdopendir(src_fd);
        if (!d) {
          close(src_fd);
          close(dst_fd);
          if (prev_fd >= 0) close(prev_fd);
          fail("fdopendir " + src_dir + ": " + std::strerror(errno));
          if (active_tasks.fetch_sub(1, std::memory_order_acq_rel) == 1) q_cv.notify_all();
          continue;
        }
        int dir_fd = dirfd(d);

        std::vector<DirTask> subdirs;
        ExcludeMatcher::Scope excl_scope = excludes.scopeForDir(task.rel);
        std::string child_rel;
        struct dirent* ent = nullptr;
        int entry_count = 0;
        while (!aborted.load(std::memory_order_acquire) && (ent = readdir(d)) != nullptr) {
          if ((++entry_count & 63) == 0 && checkAbort()) break;

          const char* name = ent->d_name;
          if (name[0] == '.' && (name[1] == '\0' || (name[1] == '.' && name[2] == '\0'))) {
            continue;
          }

          struct stat st{};
          if (fstatat(dir_fd, name, &st, AT_SYMLINK_NOFOLLOW) != 0) {
            if (errno == ENOENT) continue;
            fail("fstatat " + src_dir + "/" + name + ": " + std::strerror(errno));
            break;
          }

          child_rel.assign(task.rel);
          child_rel.push_back('/');
          child_rel.append(name);
          bool is_dir = S_ISDIR(st.st_mode);
          if (excludes.isExcluded(child_rel, is_dir, excl_scope)) continue;

          if (is_dir) {
            if (mkdirat(dst_fd, name, 0700) != 0 && errno != EEXIST) {
              fail("mkdirat " + dst_dir + "/" + name + ": " + std::strerror(errno));
              break;
            }
            dirs_created.fetch_add(1, std::memory_order_relaxed);

            if (st.st_dev != root_dev || excludes.childrenExcluded(child_rel)) {
              int cd_fd = openat(dst_fd, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
              if (cd_fd >= 0) {
                fchown(cd_fd, st.st_uid, st.st_gid);
                fchmod(cd_fd, st.st_mode & 07777);
                if (st.st_dev == root_dev) {
                  int cs_fd = openat(dir_fd, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
                  if (cs_fd >= 0) {
                    copyXattrsFd(cs_fd, cd_fd, xattr_list, xattr_val);
                    close(cs_fd);
                  }
                }
                struct timespec ts[2] = {st.st_atim, st.st_mtim};
                futimens(cd_fd, ts);
                close(cd_fd);
              }
            } else {
              bool child_has_prev = false;
              if (prev_fd >= 0) {
                struct stat pst{};
                if (fstatat(prev_fd, name, &pst, AT_SYMLINK_NOFOLLOW) == 0 && S_ISDIR(pst.st_mode)) {
                  child_has_prev = true;
                }
              }
              subdirs.push_back({child_rel, child_has_prev});
            }
          } else if (S_ISREG(st.st_mode)) {
            files_total.fetch_add(1, std::memory_order_relaxed);
            size_logical.fetch_add(st.st_size, std::memory_order_relaxed);

            bool linked = false;
            if (prev_fd >= 0) {
              struct stat pst{};
              if (fstatat(prev_fd, name, &pst, AT_SYMLINK_NOFOLLOW) == 0 &&
                  S_ISREG(pst.st_mode) &&
                  st.st_size == pst.st_size &&
                  st.st_mode == pst.st_mode &&
                  st.st_uid == pst.st_uid &&
                  st.st_gid == pst.st_gid &&
                  timesEqual(st.st_mtim, pst.st_mtim)) {
                bool meta_ok = true;
                if (!timesEqual(st.st_ctim, pst.st_ctim)) {
                  int xa = openat(dir_fd, name, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
                  int xb = openat(prev_fd, name, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
                  meta_ok = xa >= 0 && xb >= 0 && xattrsEqualFd(xa, xb);
                  if (xa >= 0) close(xa);
                  if (xb >= 0) close(xb);
                }
                if (meta_ok && linkat(prev_fd, name, dst_fd, name, 0) == 0) {
                  linked = true;
                  files_linked.fetch_add(1, std::memory_order_relaxed);
                }
              }
            }

            if (!linked && st.st_nlink > 1) {
              std::string existing;
              {
                std::lock_guard<std::mutex> lk(hardlink_mtx);
                auto it = seen_inodes.find(st.st_ino);
                if (it != seen_inodes.end()) existing = it->second;
              }
              if (!existing.empty()) {
                if (linkat(AT_FDCWD, existing.c_str(), dst_fd, name, 0) == 0) {
                  linked = true;
                  files_linked.fetch_add(1, std::memory_order_relaxed);
                }
              }
            }

            if (!linked) {
              if (checkAbort()) break;
              int in_fd = openat(dir_fd, name, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
              if (in_fd < 0) {
                if (errno == ENOENT) continue;
                fail("open source file " + src_dir + "/" + name + ": " + std::strerror(errno));
                break;
              }
              int out_fd = openat(dst_fd, name, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
              if (out_fd < 0) {
                close(in_fd);
                fail("create dest file " + dst_dir + "/" + name + ": " + std::strerror(errno));
                break;
              }
              try {
                copyFileContents(in_fd, out_fd, st.st_size, io_buf, low_priority, checkAbort);
                fchown(out_fd, st.st_uid, st.st_gid);
                fchmod(out_fd, st.st_mode & 07777);
                copyXattrsFd(in_fd, out_fd, xattr_list, xattr_val);
                struct timespec ts[2] = {st.st_atim, st.st_mtim};
                futimens(out_fd, ts);
              } catch (const std::exception& e) {
                close(in_fd);
                close(out_fd);
                fail(e.what());
                break;
              }
              close(in_fd);
              close(out_fd);

              changed.fetch_add(1, std::memory_order_relaxed);
              size_unique.fetch_add(st.st_size, std::memory_order_relaxed);

              if (st.st_nlink > 1) {
                std::lock_guard<std::mutex> lk(hardlink_mtx);
                seen_inodes.emplace(st.st_ino, dst_dir + "/" + name);
              }
            }
          } else if (S_ISLNK(st.st_mode)) {
            ssize_t n = readlinkat(dir_fd, name, link_buf.data(), link_buf.size() - 1);
            if (n < 0) {
              if (errno == ENOENT) continue;
              fail("readlinkat " + src_dir + "/" + name + ": " + std::strerror(errno));
              break;
            }
            link_buf[static_cast<size_t>(n)] = '\0';
            if (symlinkat(link_buf.data(), dst_fd, name) != 0) {
              fail("symlinkat " + dst_dir + "/" + name + ": " + std::strerror(errno));
              break;
            }
            fchownat(dst_fd, name, st.st_uid, st.st_gid, AT_SYMLINK_NOFOLLOW);
            struct timespec ts[2] = {st.st_atim, st.st_mtim};
            utimensat(dst_fd, name, ts, AT_SYMLINK_NOFOLLOW);
            symlinks_created.fetch_add(1, std::memory_order_relaxed);
          } else if (S_ISFIFO(st.st_mode) || S_ISSOCK(st.st_mode) ||
                     S_ISCHR(st.st_mode) || S_ISBLK(st.st_mode)) {
            int rc = 0;
            if (S_ISFIFO(st.st_mode)) {
              rc = mkfifoat(dst_fd, name, st.st_mode & 07777);
            } else if (S_ISSOCK(st.st_mode)) {
              rc = mknodat(dst_fd, name, S_IFSOCK | (st.st_mode & 07777), 0);
            } else {
              rc = mknodat(dst_fd, name, st.st_mode, st.st_rdev);
            }
            if (rc == 0) {
              fchownat(dst_fd, name, st.st_uid, st.st_gid, AT_SYMLINK_NOFOLLOW);
              struct timespec ts[2] = {st.st_atim, st.st_mtim};
              utimensat(dst_fd, name, ts, AT_SYMLINK_NOFOLLOW);
              specials_created.fetch_add(1, std::memory_order_relaxed);
            }
          }
        }

        if (!aborted.load(std::memory_order_acquire)) {
          fchown(dst_fd, dir_st.st_uid, dir_st.st_gid);
          fchmod(dst_fd, dir_st.st_mode & 07777);
          copyXattrsFd(dir_fd, dst_fd, xattr_list, xattr_val);
          struct timespec ts[2] = {dir_st.st_atim, dir_st.st_mtim};
          futimens(dst_fd, ts);
        }

        closedir(d);
        close(dst_fd);
        if (prev_fd >= 0) close(prev_fd);

        if (!subdirs.empty() && !aborted.load(std::memory_order_acquire)) {
          active_tasks.fetch_add(static_cast<int64_t>(subdirs.size()), std::memory_order_acq_rel);
          {
            std::lock_guard<std::mutex> lk(q_mtx);
            for (auto& s : subdirs) queue.push_back(std::move(s));
          }
          q_cv.notify_all();
        }
      } catch (const std::exception& e) {
        fail(e.what());
      }

      if (active_tasks.fetch_sub(1, std::memory_order_acq_rel) == 1) {
        q_cv.notify_all();
      }
    }
  };

  std::vector<std::thread> threads;
  threads.reserve(static_cast<size_t>(num_threads));
  for (int i = 0; i < num_threads; ++i) threads.emplace_back(worker);
  for (auto& t : threads) t.join();

  if (aborted.load(std::memory_order_acquire)) {
    throw Error(first_error.empty() ? "snapshot walk failed" : first_error);
  }

  FastSnapResult res;
  res.size_logical = size_logical.load();
  res.size_unique = size_unique.load();
  res.changed = static_cast<int>(changed.load());
  res.files_total = files_total.load();
  res.files_linked = files_linked.load();
  res.dirs_created = dirs_created.load();
  res.symlinks_created = symlinks_created.load();
  res.specials_created = specials_created.load();
  return res;
}

}
