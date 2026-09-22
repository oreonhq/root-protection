#pragma once
#include <string>
#include <vector>
#include <stdexcept>
#include <optional>

namespace orp {

class Error : public std::runtime_error {
public:
  using std::runtime_error::runtime_error;
};

struct CmdResult {
  int code = 0;
  std::string out;
  std::string err;
};

bool which(const std::string& name);
CmdResult run(const std::vector<std::string>& argv, bool check = false);
std::string runOut(const std::vector<std::string>& argv, bool check = true);
void ensureDir(const std::string& path, mode_t mode = 0755);
void ensureParent(const std::string& path);
bool pathExists(const std::string& path);
bool isDir(const std::string& path);
bool isFile(const std::string& path);
void atomicWrite(const std::string& path, const std::string& text);
std::string readFile(const std::string& path);
std::string trim(const std::string& s);
std::vector<std::string> splitLines(const std::string& s);
std::string nowStamp();
std::string hostname();
std::string kernelRelease();
std::string currentUser();
void requireRoot();
bool isRoot();

}
