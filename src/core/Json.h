#pragma once
#include <cstddef>
#include <map>
#include <stdexcept>
#include <string>
#include <variant>
#include <vector>

namespace sm
{

struct JsonException : std::runtime_error
{
  size_t position;
  JsonException(const std::string &msg, size_t pos) : std::runtime_error(msg + " (position " + std::to_string(pos) + ")"), position(pos)
  {
  }
};

struct JsonNull
{
};
using JsonArray = std::vector<struct JsonValue>;
using JsonObject = std::map<std::string, struct JsonValue>; // ordered by key? Kotlin LinkedHashMap preserves insertion order; std::map orders. For protocol not critical. We'll use vector<pair> for order.
struct JsonObjectOrdered
{
  std::vector<std::pair<std::string, struct JsonValue>> items;
  const JsonValue *get(const std::string &k) const;
  bool has(const std::string &k) const;
  void set(const std::string &k, JsonValue v);
};

struct JsonValue : std::variant<JsonNull, bool, long long, double, std::string, JsonArray, JsonObjectOrdered>
{
  using variant::variant;
  JsonValue() : variant(JsonNull{})
  {
  }
  bool isNull() const
  {
    return std::holds_alternative<JsonNull>(*this);
  }
  bool isBool() const
  {
    return std::holds_alternative<bool>(*this);
  }
  bool isInt() const
  {
    return std::holds_alternative<long long>(*this);
  }
  bool isNumber() const
  {
    return isInt() || std::holds_alternative<double>(*this);
  }
  bool isString() const
  {
    return std::holds_alternative<std::string>(*this);
  }
  bool isArray() const
  {
    return std::holds_alternative<JsonArray>(*this);
  }
  bool isObject() const
  {
    return std::holds_alternative<JsonObjectOrdered>(*this);
  }
  const bool *asBool() const
  {
    return std::get_if<bool>(this);
  }
  const long long *asInt() const
  {
    return std::get_if<long long>(this);
  }
  double asNumber(double def = 0) const;
  const std::string *asString() const
  {
    return std::get_if<std::string>(this);
  }
  const JsonArray *asArray() const
  {
    return std::get_if<JsonArray>(this);
  }
  const JsonObjectOrdered *asObject() const
  {
    return std::get_if<JsonObjectOrdered>(this);
  }
};

class Json
{
public:
  // Le format JSON5 n'est accepté que si json5 est vrai ; le protocole reste strict par défaut.
  static JsonValue parse(const std::string &text, bool json5 = false);
  static std::string write(const JsonValue &v);
};

} // namespace sm
