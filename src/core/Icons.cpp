#include "core/Icons.h"
#include "core/Base64.h"
#include <algorithm>
#include <cctype>

namespace sm
{

static bool startsWithIgnoreCase(const std::string &s, const std::string &p)
{
  if (s.size() < p.size())
    return false;
  for (size_t i = 0; i < p.size(); i++)
    if (std::tolower((unsigned char)s[i]) != std::tolower((unsigned char)p[i]))
      return false;
  return true;
}
static std::string trim(const std::string &s)
{
  size_t a = 0, b = s.size();
  while (a < b && std::isspace((unsigned char)s[a]))
    a++;
  while (b > a && std::isspace((unsigned char)s[b - 1]))
    b--;
  return s.substr(a, b - a);
}
static std::string stripWs(const std::string &s)
{
  std::string o;
  o.reserve(s.size());
  for (char c : s)
    if (!std::isspace((unsigned char)c))
      o += c;
  return o;
}
static bool containsIgnoreCase(const std::string &s, const std::string &needle)
{
  auto it = std::search(s.begin(), s.end(), needle.begin(), needle.end(), [](char a, char b) { return std::tolower((unsigned char)a) == std::tolower((unsigned char)b); });
  return it != s.end();
}

static int hexVal(char c)
{
  if (c >= '0' && c <= '9')
    return c - '0';
  if (c >= 'a' && c <= 'f')
    return 10 + c - 'a';
  if (c >= 'A' && c <= 'F')
    return 10 + c - 'A';
  return -1;
}
static std::string urlDecode(const std::string &s)
{
  std::string o;
  o.reserve(s.size());
  for (size_t i = 0; i < s.size(); i++)
  {
    if (s[i] == '%' && i + 2 < s.size())
    {
      int hi = hexVal(s[i + 1]), lo = hexVal(s[i + 2]);
      if (hi >= 0 && lo >= 0)
      {
        o.push_back((char)((hi << 4) | lo));
        i += 2;
        continue;
      }
    }
    if (s[i] == '+')
    {
      o.push_back(' ');
      continue;
    }
    o.push_back(s[i]);
  }
  return o;
}
static std::string lower(const std::string &s)
{
  std::string o = s;
  for (char &c : o)
    c = (char)std::tolower((unsigned char)c);
  return o;
}

std::optional<IconRef> Icons::parse(const std::string &raw)
{
  std::string s = trim(raw);
  if (s.empty() || (int)s.size() > MAX_CHARS)
    return std::nullopt;
  std::string sl = lower(s);
  const std::string PNG = "data:image/png;base64,";
  const std::string JPG = "data:image/jpeg;base64,";
  const std::string JPG2 = "data:image/jpg;base64,";
  const std::string SVG_B64 = "data:image/svg+xml;base64,";
  const std::string SVG_UTF8 = "data:image/svg+xml;utf8,";
  const std::string SVG_PLAIN = "data:image/svg+xml,";
  auto parseB64 = [&](IconKind kind, const std::string &mime, size_t prefixLen) -> std::optional<IconRef> {
    std::string p = stripWs(s.substr(prefixLen));
    if (p.empty() || !Base64::isValid(p))
      return std::nullopt;
    return IconRef{kind, true, p, mime};
  };
  if (startsWithIgnoreCase(s, PNG))
    return parseB64(IconKind::PNG, "image/png", PNG.size());
  if (startsWithIgnoreCase(s, JPG))
    return parseB64(IconKind::JPEG, "image/jpeg", JPG.size());
  if (startsWithIgnoreCase(s, JPG2))
    return parseB64(IconKind::JPEG, "image/jpeg", JPG2.size());
  if (startsWithIgnoreCase(s, SVG_B64))
    return parseB64(IconKind::SVG, "image/svg+xml", SVG_B64.size());
  if (startsWithIgnoreCase(s, SVG_UTF8))
    return IconRef{IconKind::SVG, false, urlDecode(s.substr(SVG_UTF8.size())), "image/svg+xml"};
  if (startsWithIgnoreCase(s, SVG_PLAIN))
  {
    std::string payload = s.substr(SVG_PLAIN.size());
    if (payload.find('%') != std::string::npos)
      payload = urlDecode(payload);
    return IconRef{IconKind::SVG, false, payload, "image/svg+xml"};
  }
  if (sl.rfind("data:image/", 0) == 0)
  {
    size_t semi = sl.find(";base64,");
    if (semi != std::string::npos)
    {
      std::string mime = sl.substr(5, semi - 5); // after data:
      IconKind kind = IconKind::OTHER;
      if (mime.find("png") != std::string::npos)
        kind = IconKind::PNG;
      else if (mime.find("jpeg") != std::string::npos || mime.find("jpg") != std::string::npos)
        kind = IconKind::JPEG;
      else if (mime.find("svg") != std::string::npos)
        kind = IconKind::SVG;
      std::string p = stripWs(s.substr(semi + 8));
      if (p.empty() || !Base64::isValid(p))
        return std::nullopt;
      return IconRef{kind, true, p, mime};
    }
  }
  if (!s.empty() && s[0] == '<' && containsIgnoreCase(s, "<svg"))
    return IconRef{IconKind::SVG, false, s, "image/svg+xml"};
  return std::nullopt;
}

} // namespace sm
