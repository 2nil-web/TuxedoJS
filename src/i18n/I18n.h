#pragma once
#include <string>
#include <vector>

namespace tuxjs {
namespace i18n {

struct LanguageInfo {
    const char* code;
    const char* nativeName;
};

void init();
void setLanguage(const char* code);
std::vector<LanguageInfo> availableLanguages();
const char* translate(const char* msgid);
std::string translate(const std::string& msgid);
const char* language();

} // namespace i18n
} // namespace tuxjs

#define _(msg) tuxjs::i18n::translate(msg)
