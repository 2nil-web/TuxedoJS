#pragma once
#include <optional>
#include <string>

namespace sm {

enum class IconKind { PNG, SVG };
struct IconRef { IconKind kind; bool base64; std::string data; bool operator==(const IconRef& o) const { return kind==o.kind && base64==o.base64 && data==o.data; } };

struct Icons {
    static constexpr int MAX_CHARS = 200000;
    static std::optional<IconRef> parse(const std::string& v);
};

} // namespace sm
