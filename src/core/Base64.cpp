#include "core/Base64.h"

namespace sm
{
static const char *B64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string Base64::encode(const uint8_t *data, size_t len)
{
  std::string out;
  out.reserve(((len + 2) / 3) * 4);
  size_t i = 0;
  for (; i + 2 < len; i += 3)
  {
    unsigned n = (data[i] << 16) | (data[i + 1] << 8) | data[i + 2];
    out += B64[(n >> 18) & 63];
    out += B64[(n >> 12) & 63];
    out += B64[(n >> 6) & 63];
    out += B64[n & 63];
  }
  if (i < len)
  {
    unsigned n = data[i] << 16;
    if (i + 1 < len)
      n |= data[i + 1] << 8;
    out += B64[(n >> 18) & 63];
    out += B64[(n >> 12) & 63];
    out += (i + 1 < len) ? B64[(n >> 6) & 63] : '=';
    out += '=';
  }
  return out;
}
std::string Base64::encode(const std::string &s)
{
  return encode((const uint8_t *)s.data(), s.size());
}

std::vector<uint8_t> Base64::decode(const std::string &s)
{
  std::vector<uint8_t> out;
  int acc = 0, bits = 0;
  for (char c : s)
  {
    if (c == '=' || c == ' ' || c == '\n' || c == '\r' || c == '\t')
    {
      if (c == '=')
        break;
      continue;
    }
    int v;
    if (c >= 'A' && c <= 'Z')
      v = c - 'A';
    else if (c >= 'a' && c <= 'z')
      v = c - 'a' + 26;
    else if (c >= '0' && c <= '9')
      v = c - '0' + 52;
    else if (c == '+' || c == '-')
      v = 62;
    else if (c == '/' || c == '_')
      v = 63;
    else
      return {};
    acc = (acc << 6) | v;
    bits += 6;
    if (bits >= 8)
    {
      bits -= 8;
      out.push_back((uint8_t)((acc >> bits) & 0xFF));
    }
  }
  return out;
}

bool Base64::isValid(const std::string &s)
{
  if (s.empty())
    return false;
  for (char c : s)
  {
    bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '+' || c == '/' || c == '=' || c == '-' || c == '_' || c == ' ' || c == '\n' || c == '\r' || c == '\t';
    if (!ok)
      return false;
  }
  return true;
}
} // namespace sm
