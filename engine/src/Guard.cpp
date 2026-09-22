#include "orp/Guard.hpp"
#include "orp/Util.hpp"
#include <algorithm>
#include <cctype>
#include <cstring>
#include <iostream>
#include <cstdlib>
#include <ctime>
#include <dirent.h>
#include <limits.h>
#include <set>
#include <sstream>
#include <syslog.h>
#include <unistd.h>

namespace orp {

static const char* kBypassFile = "/run/root-protection/guard-off-until";

static std::string lower(std::string s) {
  for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

static std::string lexNormalize(const std::string& in, const std::string& cwd) {
  if (in.empty()) return "";
  std::string path = (in[0] == '/') ? in : (cwd.empty() ? "/" : cwd) + "/" + in;
  std::vector<std::string> stack;
  std::stringstream ss(path);
  std::string tok;
  while (std::getline(ss, tok, '/')) {
    if (tok.empty() || tok == ".") continue;
    if (tok == "..") { if (!stack.empty()) stack.pop_back(); continue; }
    stack.push_back(tok);
  }
  std::string out = "/";
  for (size_t i = 0; i < stack.size(); ++i) { out += stack[i]; if (i + 1 < stack.size()) out += "/"; }
  return out;
}

static std::string realResolve(const std::string& lexPath) {
  char buf[PATH_MAX];
  if (realpath(lexPath.c_str(), buf)) return buf;
  auto slash = lexPath.find_last_of('/');
  if (slash == std::string::npos || slash == 0) return lexPath;
  std::string parent = lexPath.substr(0, slash);
  std::string base = lexPath.substr(slash + 1);
  if (realpath(parent.c_str(), buf)) {
    std::string r = buf;
    if (r == "/") return "/" + base;
    return r + "/" + base;
  }
  return lexPath;
}

namespace {
struct ProtectedSet {
  std::set<std::string> paths;
  bool has(const std::string& p) const { return paths.count(p) > 0; }
};
}

static ProtectedSet buildProtected(const Config& cfg) {
  ProtectedSet ps;
  const auto& list = cfg.guard_protected_paths.empty()
                         ? defaultProtectedPaths()
                         : cfg.guard_protected_paths;
  for (auto& raw : list) {
    auto n = lexNormalize(raw, "/");
    if (!n.empty()) ps.paths.insert(n);
  }
  return ps;
}

static bool hitsProtected(const ProtectedSet& ps, const std::string& operand,
                          const std::string& cwd, std::string* which) {
  std::string op = operand;
  for (const char* suf : {"/*", "/."}) {
    size_t n = std::strlen(suf);
    if (op.size() > n && op.compare(op.size() - n, n, suf) == 0) {
      op = op.substr(0, op.size() - n);
      break;
    }
  }
  std::string lex = lexNormalize(op, cwd);
  if (ps.has(lex)) { if (which) *which = lex; return true; }
  std::string real = lexNormalize(realResolve(lex), "/");
  if (ps.has(real)) { if (which) *which = real; return true; }
  return false;
}

static bool hitsContentsWipe(const ProtectedSet& ps,
                             const std::vector<std::string>& operands,
                             const std::string& cwd, std::string* which) {
  std::set<std::string> byParent_seen;
  std::set<std::string> parents;
  std::set<std::string> normedOps;
  for (auto& o : operands) {
    std::string lex = lexNormalize(o, cwd);
    if (lex == "/") continue;
    normedOps.insert(lex);
    auto slash = lex.find_last_of('/');
    std::string parent = (slash == 0) ? "/" : lex.substr(0, slash);
    parents.insert(parent);
  }
  for (auto& parent : parents) {
    if (!ps.has(parent)) continue;
    DIR* d = opendir(parent.c_str());
    if (!d) continue;
    std::vector<std::string> children;
    struct dirent* e;
    while ((e = readdir(d)) != nullptr) {
      std::string name = e->d_name;
      if (name == "." || name == "..") continue;
      if (!name.empty() && name[0] == '.') continue;
      children.push_back(name);
    }
    closedir(d);
    if (children.size() < 2) continue;
    bool coversAll = true;
    for (auto& c : children) {
      std::string full = (parent == "/") ? "/" + c : parent + "/" + c;
      if (!normedOps.count(full)) { coversAll = false; break; }
    }
    if (coversAll) { if (which) *which = parent + "/*"; return true; }
  }
  return false;
}

static bool isOpt(const std::string& a) { return a.size() >= 1 && a[0] == '-' && a != "-"; }

static bool shortHas(const std::string& a, char flag) {
  if (a.size() < 2 || a[0] != '-' || a[1] == '-') return false;
  return a.find(flag, 1) != std::string::npos;
}

static bool hasRecursive(const std::vector<std::string>& args) {
  for (auto& a : args) {
    if (a == "--recursive") return true;
    if (shortHas(a, 'r') || shortHas(a, 'R')) return true;
  }
  return false;
}

static bool hasNoPreserveRoot(const std::vector<std::string>& args) {
  for (auto& a : args) if (a == "--no-preserve-root") return true;
  return false;
}

static std::vector<std::string> operands(const std::vector<std::string>& args,
                                         const std::set<std::string>& needValue) {
  std::vector<std::string> out;
  bool rest = false;
  for (size_t i = 0; i < args.size(); ++i) {
    const std::string& a = args[i];
    if (rest) { out.push_back(a); continue; }
    if (a == "--") { rest = true; continue; }
    if (isOpt(a)) {
      if (needValue.count(a) && i + 1 < args.size()) ++i;
      continue;
    }
    out.push_back(a);
  }
  return out;
}

GuardVerdict guardEvaluate(const Config& cfg, const std::string& cmdRaw,
                           const std::vector<std::string>& args,
                           const std::string& cwd) {
  GuardVerdict v;
  auto ps = buildProtected(cfg);
  std::string cmd = cmdRaw;
  auto slash = cmd.find_last_of('/');
  if (slash != std::string::npos) cmd = cmd.substr(slash + 1);
  cmd = lower(cmd);

  auto block = [&](const std::string& path, const std::string& why) {
    v.blocked = true; v.path = path; v.reason = why;
  };

  if (cmd == "rm" || cmd == "rmdir" || cmd == "shred" || cmd == "unlink") {
    auto ops = operands(args, {});
    std::string which;
    for (auto& o : ops) if (hitsProtected(ps, o, cwd, &which)) { block(which, "remove protected directory"); return v; }
    if (hasNoPreserveRoot(args) && (ps.has("/"))) { block("/", "remove protected directory"); return v; }
    if (hitsContentsWipe(ps, ops, cwd, &which)) { block(which, "wipe entire contents of protected directory"); return v; }
    return v;
  }

  if (cmd == "mv" || cmd == "cp") {
    std::set<std::string> nv = {"-t", "--target-directory", "-S", "--suffix"};
    auto ops = operands(args, nv);
    bool targetDir = false;
    for (auto& a : args) if (a == "-t" || a == "--target-directory" ||
                             a.rfind("--target-directory=", 0) == 0) targetDir = true;
    std::vector<std::string> sources = ops;
    if (!targetDir && !sources.empty()) sources.pop_back();
    std::string which;
    for (auto& o : sources) if (hitsProtected(ps, o, cwd, &which)) { block(which, cmd == "mv" ? "move protected directory" : "overwrite protected directory"); return v; }
    if (hitsContentsWipe(ps, sources, cwd, &which)) { block(which, "move entire contents of protected directory"); return v; }
    return v;
  }

  if (cmd == "chmod" || cmd == "chown" || cmd == "chgrp") {
    if (!hasRecursive(args)) return v;
    auto ops = operands(args, {"--reference"});
    if (!ops.empty()) ops.erase(ops.begin());
    std::string which;
    for (auto& o : ops) if (hitsProtected(ps, o, cwd, &which)) { block(which, "recursively change ownership/permissions of protected directory"); return v; }
    if (hitsContentsWipe(ps, ops, cwd, &which)) { block(which, "recursively change ownership/permissions of protected contents"); return v; }
    return v;
  }

  if (cmd == "find") {
    bool destructive = false;
    for (size_t i = 0; i < args.size(); ++i) {
      const std::string& a = args[i];
      if (a == "-delete") destructive = true;
      if (a == "-exec" || a == "-execdir" || a == "-ok" || a == "-okdir") {
        if (i + 1 < args.size()) {
          std::string t = args[i + 1];
          auto sl = t.find_last_of('/'); if (sl != std::string::npos) t = t.substr(sl + 1);
          t = lower(t);
          if (t == "rm" || t == "shred" || t == "unlink" || t == "rmdir" || t == "mv") destructive = true;
        }
      }
    }
    if (!destructive) return v;
    std::vector<std::string> starts;
    for (auto& a : args) {
      if (a.empty()) continue;
      if (a[0] == '-' || a == "(" || a == "!" ) break;
      starts.push_back(a);
    }
    std::string which;
    for (auto& o : starts) if (hitsProtected(ps, o, cwd, &which)) { block(which, "find -delete inside protected directory"); return v; }
    return v;
  }

  if (cmd == "rsync") {
    bool del = false;
    for (auto& a : args) if (a.rfind("--delete", 0) == 0 || a == "--del") del = true;
    if (!del) return v;
    auto ops = operands(args, {"-e", "--rsh", "--exclude", "--include", "--exclude-from",
                               "--include-from", "--files-from", "--out-format", "--log-file",
                               "--compare-dest", "--copy-dest", "--link-dest", "-T", "--temp-dir",
                               "--partial-dir", "--backup-dir", "--chmod", "--block-size", "-B",
                               "--timeout", "--bwlimit", "--modify-window", "--max-size", "--min-size"});
    if (ops.empty()) return v;
    std::string dest = ops.back();
    std::string which;
    if (hitsProtected(ps, dest, cwd, &which)) { block(which, "rsync --delete into protected directory"); return v; }
    return v;
  }

  return v;
}

static void ensureRunDir() { ensureDir("/run/root-protection"); }

bool guardBypassActive(long* remaining_sec) {
  if (!isFile(kBypassFile)) return false;
  try {
    long until = std::stol(trim(readFile(kBypassFile)));
    long now = static_cast<long>(time(nullptr));
    if (now < until) { if (remaining_sec) *remaining_sec = until - now; return true; }
  } catch (...) {}
  return false;
}

static long parseDuration(const std::string& d) {
  if (d.empty()) return 600;
  long num = 0; size_t i = 0;
  while (i < d.size() && std::isdigit(static_cast<unsigned char>(d[i]))) { num = num * 10 + (d[i] - '0'); ++i; }
  if (num <= 0) return 600;
  char unit = (i < d.size()) ? d[i] : 'm';
  switch (unit) {
    case 's': return num;
    case 'h': return num * 3600;
    case 'd': return num * 86400;
    case 'm': default: return num * 60;
  }
}

int guardOff(const std::string& duration) {
  requireRoot();
  ensureRunDir();
  long secs = parseDuration(duration);
  long until = static_cast<long>(time(nullptr)) + secs;
  atomicWrite(kBypassFile, std::to_string(until) + "\n");
  openlog("root-protection", LOG_PID, LOG_AUTHPRIV);
  syslog(LOG_WARNING, "guard bypass window opened for %lds (user=%s)", secs, currentUser().c_str());
  closelog();
  std::cout << "root-protection guard paused for " << secs << "s. re-enable now with: root-protection guard on\n";
  return 0;
}

int guardOn() {
  requireRoot();
  if (isFile(kBypassFile)) ::unlink(kBypassFile);
  openlog("root-protection", LOG_PID, LOG_AUTHPRIV);
  syslog(LOG_WARNING, "guard bypass window closed (user=%s)", currentUser().c_str());
  closelog();
  std::cout << "root-protection guard active\n";
  return 0;
}

static void logGuard(const Config& cfg, int prio, const std::string& msg) {
  openlog("root-protection", LOG_PID, LOG_AUTHPRIV);
  syslog(prio, "%s", msg.c_str());
  closelog();
  try {
    ensureDir("/var/log/root-protection");
    std::string line = nowStamp() + " " + msg + "\n";
    FILE* f = fopen(cfg.guard_log.c_str(), "a");
    if (f) { fputs(line.c_str(), f); fclose(f); }
  } catch (...) {}
}

static std::string joinArgs(const std::string& cmd, const std::vector<std::string>& args) {
  std::string s = cmd;
  for (auto& a : args) s += " " + a;
  if (s.size() > 400) s = s.substr(0, 400) + "...";
  return s;
}

int guardCheck(const Config& cfg, const std::string& cmd,
               const std::vector<std::string>& args) {
  if (!cfg.guard_enabled) return 0;
  char cwdbuf[PATH_MAX];
  std::string cwd = getcwd(cwdbuf, sizeof(cwdbuf)) ? cwdbuf : "/";
  auto v = guardEvaluate(cfg, cmd, args, cwd);
  if (!v.blocked) return 0;

  std::string line = joinArgs(cmd, args);

  const char* force = getenv("RP_GUARD_FORCE");
  if (force && std::string(force) == "1") {
    logGuard(cfg, LOG_WARNING, "guard override (RP_GUARD_FORCE) allowed: " + line);
    return 0;
  }
  if (guardBypassActive()) {
    logGuard(cfg, LOG_WARNING, "guard bypass-window allowed: " + line);
    return 0;
  }

  bool tty = isatty(STDIN_FILENO) && isatty(STDERR_FILENO);
  if (cfg.guard_require_confirm && tty) {
    fprintf(stderr,
            "root-protection: refusing to let '%s' %s: %s\n",
            cmd.c_str(), v.reason.c_str(), v.path.c_str());
    fprintf(stderr, "  to proceed, retype the exact path (or anything else to abort): ");
    fflush(stderr);
    std::string answer;
    if (!std::getline(std::cin, answer)) answer.clear();
    answer = trim(answer);
    if (answer == v.path) {
      logGuard(cfg, LOG_WARNING, "guard override (retyped path) allowed: " + line);
      return 0;
    }
    logGuard(cfg, LOG_WARNING, "guard BLOCKED (" + v.path + "): " + line);
    fprintf(stderr, "root-protection: aborted (path did not match). no files were touched.\n");
    return 1;
  }

  logGuard(cfg, LOG_WARNING, "guard BLOCKED (" + v.path + "): " + line);
  fprintf(stderr,
          "root-protection: refused '%s' %s: %s\n"
          "  this would damage a protected path. to override: "
          "root-protection guard off --for 10m  (or set [guard] enabled=false)\n",
          cmd.c_str(), v.reason.c_str(), v.path.c_str());
  return 1;
}

std::string guardStatusText(const Config& cfg) {
  std::ostringstream o;
  o << "guard        : " << (cfg.guard_enabled ? "on" : "off") << "\n";
  o << "require retype: " << (cfg.guard_require_confirm ? "yes" : "no") << "\n";
  auto ps = buildProtected(cfg);
  o << "protected    : " << ps.paths.size() << " paths\n";
  long rem = 0;
  if (guardBypassActive(&rem)) o << "bypass       : ACTIVE (" << rem << "s left)\n";
  else o << "bypass       : none\n";
  return o.str();
}

}
