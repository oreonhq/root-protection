#pragma once
#include <string>
#include <map>
#include <vector>
#include <optional>
#include <cstdint>

namespace orp {

class Json {
public:
  enum class Type { Null, Bool, Number, String, Object, Array };

  Type type = Type::Null;
  bool b = false;
  double n = 0;
  std::string s;
  std::map<std::string, Json> obj;
  std::vector<Json> arr;

  static Json object() { Json j; j.type = Type::Object; return j; }
  static Json array() { Json j; j.type = Type::Array; return j; }
  static Json boolean(bool v) { Json j; j.type = Type::Bool; j.b = v; return j; }
  static Json number(double v) { Json j; j.type = Type::Number; j.n = v; return j; }
  static Json string(const std::string& v) { Json j; j.type = Type::String; j.s = v; return j; }

  Json& operator[](const std::string& key);
  const Json& at(const std::string& key) const;
  bool has(const std::string& key) const;
  std::string getString(const std::string& key, const std::string& def = "") const;
  int64_t getInt(const std::string& key, int64_t def = 0) const;
  bool getBool(const std::string& key, bool def = false) const;
  double getNumber(const std::string& key, double def = 0) const;

  std::string dump(int indent = 2) const;
  static Json parse(const std::string& text);
};

}
