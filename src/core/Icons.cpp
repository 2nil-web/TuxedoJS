#include "core/Icons.h"
#include "core/Base64.h"
#include <algorithm>
#include <cctype>

namespace sm {

static bool startsWithIgnoreCase(const std::string& s, const std::string& p) {
    if (s.size() < p.size()) return false;
    for (size_t i = 0; i < p.size(); i++) if (std::tolower((unsigned char)s[i]) != std::tolower((unsigned char)p[i])) return false;
    return true;
}
static std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace((unsigned char)s[a])) a++;
    while (b > a && std::isspace((unsigned char)s[b-1])) b--;
    return s.substr(a, b-a);
}
static std::string stripWs(const std::string& s) {
    std::string o; o.reserve(s.size());
    for (char c : s) if (!std::isspace((unsigned char)c)) o += c;
    return o;
}
static bool containsIgnoreCase(const std::string& s, const std::string& needle) {
    auto it = std::search(s.begin(), s.end(), needle.begin(), needle.end(), [](char a,char b){return std::tolower((unsigned char)a)==std::tolower((unsigned char)b);});
    return it != s.end();
}

std::optional<IconRef> Icons::parse(const std::string& raw) {
    std::string s = trim(raw);
    if (s.empty() || (int)s.size() > MAX_CHARS) return std::nullopt;
    const std::string PNG = "data:image/png;base64,";
    const std::string SVG = "data:image/svg+xml;base64,";
    if (startsWithIgnoreCase(s, PNG)) {
        std::string p = stripWs(s.substr(PNG.size()));
        if (p.empty() || !Base64::isValid(p)) return std::nullopt;
        return IconRef{IconKind::PNG, true, p};
    }
    if (startsWithIgnoreCase(s, SVG)) {
        std::string p = stripWs(s.substr(SVG.size()));
        if (p.empty() || !Base64::isValid(p)) return std::nullopt;
        return IconRef{IconKind::SVG, true, p};
    }
    if (!s.empty() && s[0] == '<' && containsIgnoreCase(s, "<svg")) return IconRef{IconKind::SVG, false, s};
    return std::nullopt;
}

} // namespace sm
