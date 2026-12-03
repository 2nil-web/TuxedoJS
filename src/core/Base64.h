#pragma once
#include <string>
#include <vector>
#include <cstdint>

namespace sm {
struct Base64 {
    static std::string encode(const uint8_t* data, size_t len);
    static std::string encode(const std::string& s);
    static std::vector<uint8_t> decode(const std::string& s);
    static bool isValid(const std::string& s);
};
} // namespace sm
