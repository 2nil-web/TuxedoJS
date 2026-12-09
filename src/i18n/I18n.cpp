#include "i18n/I18n.h"
#include "i18n/catalog_data.h"
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string_view>
#if defined(_WIN32)
#include <windows.h>
#endif

namespace tuxjs {
namespace i18n {
namespace {
struct Catalog { const unsigned char* data; std::size_t size; };
Catalog catalogFor(const char* code) {
    if (std::strcmp(code, "fr") == 0) return {mo_fr, mo_fr_size};
    if (std::strcmp(code, "es") == 0) return {mo_es, mo_es_size};
    return {mo_en, mo_en_size};
}
std::string normalize(std::string value) {
    const auto dot = value.find('.'); if (dot != std::string::npos) value.erase(dot);
    const auto at = value.find('@'); if (at != std::string::npos) value.erase(at);
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return value;
}
const char* languageFromEnvPart(const char* value) {
    if (!value || !*value) return nullptr;
    const std::string v = normalize(value);
    const std::string code = v.substr(0, 2);
    if (code == "en") return "en";
    if (code == "fr") return "fr";
    if (code == "es") return "es";
    return nullptr;
}
#if defined(_WIN32)
const char* languageFromWindowsLocale() {
    LANGID id = GetUserDefaultUILanguage();
    if (id == 0) id = LANGIDFROMLCID(GetUserDefaultLCID());
    switch (PRIMARYLANGID(id)) {
        case LANG_FRENCH: return "fr";
        case LANG_SPANISH: return "es";
        case LANG_ENGLISH: return "en";
        default: return nullptr;
    }
}
#endif
const char* selectLanguage() {
    if (const char* l = languageFromEnvPart(std::getenv("TUXJS_LANG"))) return l;
    if (const char* languages = std::getenv("LANGUAGE")) {
        std::string list = languages; std::size_t start = 0;
        while (start <= list.size()) {
            const std::size_t end = list.find(':', start);
            const std::string part = list.substr(start, end == std::string::npos ? std::string::npos : end - start);
            if (const char* l = languageFromEnvPart(part.c_str())) return l;
            if (end == std::string::npos) break;
            start = end + 1;
        }
    }
    if (const char* l = languageFromEnvPart(std::getenv("LC_ALL"))) return l;
    if (const char* l = languageFromEnvPart(std::getenv("LC_MESSAGES"))) return l;
    if (const char* l = languageFromEnvPart(std::getenv("LANG"))) return l;
#if defined(_WIN32)
    if (const char* l = languageFromWindowsLocale()) return l;
#endif
    return "en";
}
std::uint32_t readU32(const unsigned char* p) {
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}
bool validCatalog(const Catalog& c) { return c.data && c.size >= 28 && readU32(c.data) == 0x950412deu; }
std::string_view stringAt(const Catalog& c, std::uint32_t tableOffset, std::uint32_t index) {
    const std::uint32_t entry = tableOffset + index * 8;
    if (entry + 8 > c.size) return {};
    const std::uint32_t len = readU32(c.data + entry);
    const std::uint32_t off = readU32(c.data + entry + 4);
    if (off > c.size || len > c.size - off) return {};
    return {reinterpret_cast<const char*>(c.data + off), len};
}
const char* lookup(const Catalog& c, std::string_view msgid) {
    if (!validCatalog(c)) return nullptr;
    const std::uint32_t count = readU32(c.data + 8);
    const std::uint32_t origOff = readU32(c.data + 12);
    const std::uint32_t transOff = readU32(c.data + 16);
    std::uint32_t lo = 0, hi = count;
    while (lo < hi) {
        const std::uint32_t mid = lo + (hi - lo) / 2;
        const std::string_view candidate = stringAt(c, origOff, mid);
        if (candidate < msgid) lo = mid + 1; else hi = mid;
    }
    if (lo >= count) return nullptr;
    if (stringAt(c, origOff, lo) != msgid) return nullptr;
    const std::string_view translation = stringAt(c, transOff, lo);
    return translation.data() ? translation.data() : nullptr;
}
bool initialized = false;
const char* currentLanguage = "en";
Catalog currentCatalog{nullptr, 0};
} // namespace

void setLanguage(const char* code) {
    initialized = true;
    currentLanguage = languageFromEnvPart(code);
    if (!currentLanguage) {
        if (!code || !*code || std::strcmp(code, "system") == 0 || std::strcmp(code, "auto") == 0)
            currentLanguage = selectLanguage();
        else currentLanguage = "en";
    }
    currentCatalog = catalogFor(currentLanguage);
}
void init() { if (!initialized) setLanguage("system"); }
std::vector<LanguageInfo> availableLanguages() {
    return { {"system","System"}, {"en","English"}, {"fr","Français"}, {"es","Español"} };
}
const char* translate(const char* msgid) {
    if (!msgid || !*msgid) return msgid ? msgid : "";
    init();
    const char* result = lookup(currentCatalog, msgid);
    return result ? result : msgid;
}
std::string translate(const std::string& msgid) { return translate(msgid.c_str()); }
const char* language() { init(); return currentLanguage; }
} // namespace i18n
} // namespace tuxjs
