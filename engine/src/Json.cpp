#include "orp/Json.hpp"
#include "orp/Util.hpp"
#include <cctype>
#include <cmath>
#include <sstream>

namespace orp {

Json& Json::operator[](const std::string& key) {
  type = Type::Object;
  return obj[key];
}

const Json& Json::at(const std::string& key) const {
  static Json nullj;
  auto it = obj.find(key);
  return it == obj.end() ? nullj : it->second;
}

bool Json::has(const std::string& key) const {
  return type == Type::Object && obj.count(key);
}

std::string Json::getString(const std::string& key, const std::string& def) const {
  if (!has(key)) return def;
  const auto& v = at(key);
  if (v.type == Type::String) return v.s;
  if (v.type == Type::Number) {
    if (v.n == static_cast<int64_t>(v.n)) return std::to_string(static_cast<int64_t>(v.n));
    return std::to_string(v.n);
  }
  if (v.type == Type::Bool) return v.b ? "true" : "false";
  return def;
}

int64_t Json::getInt(const std::string& key, int64_t def) const {
  if (!has(key)) return def;
  const auto& v = at(key);
  if (v.type == Type::Number) return static_cast<int64_t>(v.n);
  if (v.type == Type::String) {
    try { return std::stoll(v.s); } catch (...) { return def; }
  }
  if (v.type == Type::Bool) return v.b ? 1 : 0;
  return def;
}

bool Json::getBool(const std::string& key, bool def) const {
  if (!has(key)) return def;
  const auto& v = at(key);
  if (v.type == Type::Bool) return v.b;
  if (v.type == Type::Number) return v.n != 0;
  if (v.type == Type::String) return v.s == "true" || v.s == "1";
  return def;
}

double Json::getNumber(const std::string& key, double def) const {
  if (!has(key)) return def;
  const auto& v = at(key);
  if (v.type == Type::Number) return v.n;
  if (v.type == Type::String) {
    try { return std::stod(v.s); } catch (...) { return def; }
  }
  return def;
}

static void dumpValue(const Json& j, std::ostringstream& o, int indent, int level);

static void dumpObject(const Json& j, std::ostringstream& o, int indent, int level) {
  o << "{";
  bool first = true;
  std::string pad(static_cast<size_t>((level + 1) * indent), ' ');
  std::string pad0(static_cast<size_t>(level * indent), ' ');
  for (auto& [k, v] : j.obj) {
    if (!first) o << ",";
    first = false;
    if (indent) o << "\n" << pad;
    o << "\"" << k << "\": ";
    dumpValue(v, o, indent, level + 1);
  }
  if (indent && !j.obj.empty()) o << "\n" << pad0;
  o << "}";
}

static void dumpValue(const Json& j, std::ostringstream& o, int indent, int level) {
  switch (j.type) {
    case Json::Type::Null: o << "null"; break;
    case Json::Type::Bool: o << (j.b ? "true" : "false"); break;
    case Json::Type::Number: {
      if (j.n == static_cast<int64_t>(j.n)) o << static_cast<int64_t>(j.n);
      else o << j.n;
      break;
    }
    case Json::Type::String: {
      o << "\"";
      for (char c : j.s) {
        if (c == '"' || c == '\\') o << '\\' << c;
        else if (c == '\n') o << "\\n";
        else if (c == '\t') o << "\\t";
        else o << c;
      }
      o << "\"";
      break;
    }
    case Json::Type::Object: dumpObject(j, o, indent, level); break;
    case Json::Type::Array: {
      o << "[";
      for (size_t i = 0; i < j.arr.size(); ++i) {
        if (i) o << ", ";
        dumpValue(j.arr[i], o, indent, level + 1);
      }
      o << "]";
      break;
    }
  }
}

std::string Json::dump(int indent) const {
  std::ostringstream o;
  dumpValue(*this, o, indent, 0);
  o << "\n";
  return o.str();
}

struct Parser {
  const std::string& t;
  size_t i = 0;
  explicit Parser(const std::string& text) : t(text) {}
  void skip() {
    while (i < t.size() && std::isspace(static_cast<unsigned char>(t[i]))) ++i;
  }
  char peek() { skip(); return i < t.size() ? t[i] : '\0'; }
  char get() { skip(); return i < t.size() ? t[i++] : '\0'; }
  Json parseValue();
  Json parseString() {
    get();
    std::string s;
    while (i < t.size()) {
      char c = t[i++];
      if (c == '"') break;
      if (c == '\\' && i < t.size()) {
        char e = t[i++];
        if (e == 'n') s.push_back('\n');
        else if (e == 't') s.push_back('\t');
        else s.push_back(e);
      } else s.push_back(c);
    }
    return Json::string(s);
  }
  Json parseNumber() {
    size_t start = i;
    if (t[i] == '-') ++i;
    while (i < t.size() && (std::isdigit(static_cast<unsigned char>(t[i])) || t[i] == '.' || t[i] == 'e' || t[i] == 'E' || t[i] == '+')) ++i;
    return Json::number(std::stod(t.substr(start, i - start)));
  }
  Json parseObject() {
    get();
    Json j = Json::object();
    skip();
    if (peek() == '}') { get(); return j; }
    while (true) {
      auto key = parseString();
      if (get() != ':') throw Error("json expected :");
      j.obj[key.s] = parseValue();
      char c = get();
      if (c == '}') break;
      if (c != ',') throw Error("json expected , or }");
    }
    return j;
  }
  Json parseArray() {
    get();
    Json j = Json::array();
    skip();
    if (peek() == ']') { get(); return j; }
    while (true) {
      j.arr.push_back(parseValue());
      char c = get();
      if (c == ']') break;
      if (c != ',') throw Error("json expected , or ]");
    }
    return j;
  }
};

Json Parser::parseValue() {
  char c = peek();
  if (c == '{') return parseObject();
  if (c == '[') return parseArray();
  if (c == '"') return parseString();
  if (c == 't') { i += 4; return Json::boolean(true); }
  if (c == 'f') { i += 5; return Json::boolean(false); }
  if (c == 'n') { i += 4; return Json{}; }
  if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) return parseNumber();
  throw Error("json parse error");
}

Json Json::parse(const std::string& text) {
  Parser p(text);
  return p.parseValue();
}

}
