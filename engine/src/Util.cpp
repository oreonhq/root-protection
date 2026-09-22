#include "orp/Util.hpp"
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#include <cerrno>
#include <pwd.h>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <chrono>
#include <iomanip>
#include <filesystem>

namespace fs = std::filesystem;
namespace orp {

bool which(const std::string& name) {
  const char* path = getenv("PATH");
  if (!path) path = "/usr/bin:/bin:/usr/sbin:/sbin";
  std::stringstream ss(path);
  std::string dir;
  while (std::getline(ss, dir, ':')) {
    std::string cand = dir + "/" + name;
    if (access(cand.c_str(), X_OK) == 0) return true;
  }
  return false;
}

CmdResult run(const std::vector<std::string>& argv, bool check) {
  if (argv.empty()) throw Error("empty command");
  int outpipe[2], errpipe[2];
  if (pipe(outpipe) != 0 || pipe(errpipe) != 0) throw Error("pipe failed");
  pid_t pid = fork();
  if (pid < 0) throw Error("fork failed");
  if (pid == 0) {
    dup2(outpipe[1], STDOUT_FILENO);
    dup2(errpipe[1], STDERR_FILENO);
    close(outpipe[0]); close(outpipe[1]);
    close(errpipe[0]); close(errpipe[1]);
    std::vector<char*> av;
    for (auto& a : argv) av.push_back(const_cast<char*>(a.c_str()));
    av.push_back(nullptr);
    execvp(av[0], av.data());
    _exit(127);
  }
  close(outpipe[1]); close(errpipe[1]);
  CmdResult r;
  char buf[4096];
  pollfd fds[2] = {{outpipe[0], POLLIN, 0}, {errpipe[0], POLLIN, 0}};
  int open_fds = 2;
  while (open_fds > 0) {
    int pr = ::poll(fds, 2, -1);
    if (pr < 0) {
      if (errno == EINTR) continue;
      break;
    }
    for (int i = 0; i < 2; ++i) {
      if (fds[i].fd < 0 || !(fds[i].revents & (POLLIN | POLLHUP | POLLERR))) continue;
      ssize_t n = ::read(fds[i].fd, buf, sizeof(buf));
      if (n > 0) {
        (i == 0 ? r.out : r.err).append(buf, static_cast<size_t>(n));
      } else if (n == 0 || errno != EINTR) {
        fds[i].fd = -1;
        --open_fds;
      }
    }
  }
  close(outpipe[0]); close(errpipe[0]);
  int st = 0;
  waitpid(pid, &st, 0);
  r.code = WIFEXITED(st) ? WEXITSTATUS(st) : 128;
  if (check && r.code != 0)
    throw Error("command failed (" + std::to_string(r.code) + "): " + argv[0] + "\n" + r.err);
  return r;
}

std::string runOut(const std::vector<std::string>& argv, bool check) {
  auto r = run(argv, check);
  return trim(r.out);
}

void ensureDir(const std::string& path, mode_t mode) {
  std::error_code ec;
  fs::create_directories(path, ec);
  chmod(path.c_str(), mode);
}

void ensureParent(const std::string& path) {
  auto p = fs::path(path).parent_path();
  if (!p.empty()) ensureDir(p.string());
}

bool pathExists(const std::string& path) { return fs::exists(path); }
bool isDir(const std::string& path) { return fs::is_directory(path); }
bool isFile(const std::string& path) { return fs::is_regular_file(path); }

void atomicWrite(const std::string& path, const std::string& text) {
  ensureParent(path);
  std::string tmp = path + ".tmp";
  {
    std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
    if (!f) throw Error("cannot write " + tmp);
    f << text;
    f.flush();
  }
  if (rename(tmp.c_str(), path.c_str()) != 0) throw Error("rename failed for " + path);
}

std::string readFile(const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  if (!f) throw Error("cannot read " + path);
  std::ostringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

std::string trim(const std::string& s) {
  size_t a = 0, b = s.size();
  while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\n' || s[a] == '\r')) ++a;
  while (b > a && (s[b-1] == ' ' || s[b-1] == '\t' || s[b-1] == '\n' || s[b-1] == '\r')) --b;
  return s.substr(a, b - a);
}

std::vector<std::string> splitLines(const std::string& s) {
  std::vector<std::string> out;
  std::stringstream ss(s);
  std::string line;
  while (std::getline(ss, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    out.push_back(line);
  }
  return out;
}

std::string nowStamp() {
  auto now = std::chrono::system_clock::now();
  std::time_t t = std::chrono::system_clock::to_time_t(now);
  std::tm tm{};
  localtime_r(&t, &tm);
  char buf[64];
  std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &tm);
  return buf;
}

std::string hostname() {
  char buf[256]{};
  if (gethostname(buf, sizeof(buf) - 1) == 0) return buf;
  return "unknown";
}

std::string kernelRelease() {
  auto r = run({"uname", "-r"}, false);
  return trim(r.out.empty() ? "unknown" : r.out);
}

std::string currentUser() {
  if (const char* sudo = getenv("SUDO_USER")) return sudo;
  passwd* pw = getpwuid(geteuid());
  return pw ? pw->pw_name : "root";
}

bool isRoot() { return geteuid() == 0; }

void requireRoot() {
  if (!isRoot()) throw Error("this command needs root (try pkexec or sudo)");
}

}
