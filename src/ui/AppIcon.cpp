#include "ui/AppIcon.h"
#include <FL/Fl_PNG_Image.H>
#include <FL/Fl_Window.H>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#if defined(_WIN32)
#include <windows.h>
#if defined(TUXJS_EMBEDDED_PNG)
#include "msvc/resource.h"
#endif
#else
#include <unistd.h>
#endif

#if defined(__linux__) && defined(TUXJS_EMBEDDED_PNG)
extern "C" const char _binary_SmartTuxJS_png_start[];
extern "C" const char _binary_SmartTuxJS_png_end[];
#endif

namespace fs = std::filesystem;
namespace tuxjs
{
namespace ui
{
namespace
{
std::string executableDir()
{
#if defined(_WIN32)
  char path[MAX_PATH];
  DWORD n = GetModuleFileNameA(nullptr, path, MAX_PATH);
  if (n == 0 || n >= MAX_PATH)
    return {};
#else
  char path[4096];
  ssize_t n = readlink("/proc/self/exe", path, sizeof(path) - 1);
  if (n <= 0)
    return {};
  path[n] = '\0';
#endif
  return fs::path(path).parent_path().string();
}
bool readPng(const fs::path &path, std::string &out)
{
  std::ifstream f(path, std::ios::binary);
  if (!f)
    return false;
  std::ostringstream ss;
  ss << f.rdbuf();
  out = ss.str();
  return !out.empty();
}
bool readEmbeddedPng(std::string &out)
{
#if defined(_WIN32) && defined(TUXJS_EMBEDDED_PNG)
  HRSRC r = FindResource(nullptr, MAKEINTRESOURCE(IDR_APP_PNG), RT_RCDATA);
  if (!r)
    return false;
  HGLOBAL mem = LoadResource(nullptr, r);
  if (!mem)
    return false;
  DWORD size = SizeofResource(nullptr, r);
  const char *data = static_cast<const char *>(LockResource(mem));
  if (!data || size == 0)
    return false;
  out.assign(data, data + size);
  return !out.empty();
#elif defined(__linux__) && defined(TUXJS_EMBEDDED_PNG)
  const char *begin = _binary_SmartTuxJS_png_start;
  const char *end = _binary_SmartTuxJS_png_end;
  if (end <= begin)
    return false;
  out.assign(begin, end);
  return !out.empty();
#else
  (void)out;
  return false;
#endif
}
} // namespace
void installAppIcon()
{
  std::string png;
  if (!readEmbeddedPng(png))
  {
    const std::string dir = executableDir();
    if ((dir.empty() || !readPng(fs::path(dir) / "SmartTuxJS.png", png)) && !readPng("SmartTuxJS.png", png))
      return;
  }
  auto *icon = new Fl_PNG_Image(nullptr, reinterpret_cast<const unsigned char *>(png.data()), static_cast<int>(png.size()));
  if (icon->fail())
  {
    delete icon;
    return;
  }
  icon->scale(64, 64);
  Fl_Window::default_icon(icon);
}
} // namespace ui
} // namespace tuxjs
