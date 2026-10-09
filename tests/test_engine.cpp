#include "orp/Json.hpp"
#include "orp/Config.hpp"
#include "orp/Util.hpp"
#include <cassert>
#include <iostream>
#include <filesystem>
#include <cstdlib>
#include <unistd.h>

namespace fs = std::filesystem;

static int fails = 0;
#define CHECK(cond) do { if (!(cond)) { std::cerr << "FAIL " << #cond << " at " << __LINE__ << "\n"; ++fails; } } while(0)

int main() {
  using namespace orp;

  {
    Json j = Json::object();
    j["id"] = Json::number(42);
    j["name"] = Json::string("hello");
    j["ok"] = Json::boolean(true);
    auto text = j.dump();
    auto p = Json::parse(text);
    CHECK(p.getInt("id") == 42);
    CHECK(p.getString("name") == "hello");
    CHECK(p.getBool("ok") == true);
  }

  {
    auto c = Config::load("/nonexistent/path.toml");
    CHECK(c.enabled == false);
    CHECK(c.retention.daily == 7);
    CHECK(!c.excludes.empty());
  }

  {
    auto dir = fs::temp_directory_path() / "orp-test-XXXXXX";
    auto tmpl = dir.string();
    std::string mutable_tmpl = tmpl;
    auto path = fs::temp_directory_path() / ("orp-cfg-" + std::to_string(getpid()) + ".toml");
    Config c;
    c.enabled = true;
    c.snapshot_dir = "/tmp/orp-snaps";
    c.retention.number_limit = 3;
    c.guard_enabled = false;
    c.save(path.string());
    auto loaded = Config::load(path.string());
    CHECK(loaded.enabled == true);
    CHECK(loaded.snapshot_dir == "/tmp/orp-snaps");
    CHECK(loaded.retention.number_limit == 3);
    CHECK(loaded.guard_enabled == false);
    fs::remove(path);
  }

  CHECK(trim("  x  ") == "x");
  CHECK(!nowStamp().empty());
  CHECK(which("ls") == true);

  if (fails) {
    std::cerr << fails << " checks failed\n";
    return 1;
  }
  std::cout << "all tests passed\n";
  return 0;
}
