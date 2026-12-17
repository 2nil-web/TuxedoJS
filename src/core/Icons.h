#pragma once
#include <optional>
#include <string>

namespace sm
{

enum class IconKind
{
  PNG,
  SVG,
  JPEG,
  OTHER
};
struct IconRef
{
  IconKind kind;
  bool base64;
  std::string data;
  std::string mime;
  bool operator==(const IconRef &o) const
  {
    return kind == o.kind && base64 == o.base64 && data == o.data && mime == o.mime;
  }
};

struct Icons
{
  static constexpr int MAX_CHARS = 400000;
  static std::optional<IconRef> parse(const std::string &v);
};

} // namespace sm
