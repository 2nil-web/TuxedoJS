#pragma once

#include <string>

namespace sm {

// TuxedoJS follows Semantic Versioning 2.0.0 (https://semver.org/).
constexpr const char* kVersion = "0.1.0";
constexpr const char* kProtocol = "tuxedo-ui/1";

// Strict MAJOR.MINOR.PATCH form: no leading zero and only decimal digits.
inline bool isValidSemVer(const std::string& value) {
    std::size_t start = 0;
    for (int part = 0; part < 3; ++part) {
        const std::size_t dot = value.find('.', start);
        if (part < 2 ? dot == std::string::npos : dot != std::string::npos) return false;
        const std::string number = value.substr(start, dot - start);
        if (number.empty()) return false;
        if (number.size() > 1 && number.front() == '0') return false;
        for (const char c : number) {
            if (c < '0' || c > '9') return false;
        }
        start = dot == std::string::npos ? value.size() : dot + 1;
    }
    return true;
}

} // namespace sm
