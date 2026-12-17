#include "data/ScriptStore.h"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>
#include <stdexcept>

namespace fs = std::filesystem;
namespace sm
{

static std::string homeDir()
{
#if defined(_WIN32)
  if (const char *h = std::getenv("USERPROFILE"); h && *h)
    return h;
#endif
  if (const char *h = std::getenv("HOME"); h && *h)
    return h;
  return ".";
}

std::string ScriptRecord::displayName() const
{
  if (!name.empty())
    return name;
  if (!scriptPath.empty())
    return fs::path(scriptPath).filename().string();
  return id;
}

std::string ScriptStore::defaultBaseDir()
{
  return (fs::path(homeDir()) / ".config" / "tuxjs").string();
}

ScriptStore::ScriptStore(std::string dir)
{
  if (dir.empty())
    dir = defaultBaseDir();
  baseDir = dir;
  std::error_code ec;
  fs::create_directories(baseDir, ec);
  fs::create_directories(keysDir(), ec);
  fs::create_directories(scriptsDir(), ec);
  fs::create_directories(iconsDir(), ec);
}

std::string ScriptStore::keysDir() const
{
  return (fs::path(baseDir) / "keys").string();
}
std::string ScriptStore::scriptsDir() const
{
  return (fs::path(baseDir) / "scripts").string();
}
std::string ScriptStore::scriptsPath() const
{
  return (fs::path(baseDir) / "scripts.json").string();
}
std::string ScriptStore::settingsPath() const
{
  return (fs::path(baseDir) / "settings.json").string();
}
std::string ScriptStore::iconsDir() const
{
  return (fs::path(baseDir) / "icons").string();
}

std::string ScriptStore::readFile(const std::string &path)
{
  std::ifstream f(path, std::ios::binary);
  if (!f)
    return {};
  std::ostringstream ss;
  ss << f.rdbuf();
  return ss.str();
}
bool ScriptStore::writeFile(const std::string &path, const std::string &content)
{
  std::error_code ec;
  fs::create_directories(fs::path(path).parent_path(), ec);
  std::ofstream f(path, std::ios::binary | std::ios::trunc);
  if (!f)
    return false;
  f << content;
  return f.good();
}
std::string ScriptStore::genId()
{
  static std::mt19937_64 rng{std::random_device{}()};
  static const char *hex = "0123456789abcdef";
  std::string s(32, '0');
  for (int i = 0; i < 32; i++)
    s[i] = hex[rng() % 16];
  return s;
}
std::string ScriptStore::makeId()
{
  return genId();
}

std::vector<std::string> ScriptStore::knownPermissions()
{
  return {"ssh.connect", "ssh.exec", "ssh.shell", "net.wol", "net.media"};
}

static std::vector<std::string> readStringArray(const JsonValue *v)
{
  std::vector<std::string> out;
  if (!v || !v->isArray())
    return out;
  for (const auto &it : *v->asArray())
    if (it.isString())
      out.push_back(*it.asString());
  return out;
}

std::vector<ScriptRecord> ScriptStore::loadScripts()
{
  std::vector<ScriptRecord> out;
  const std::string txt = readFile(scriptsPath());
  if (txt.empty())
    return out;
  try
  {
    JsonValue v = Json::parse(txt);
    if (!v.isArray())
      return out;
    for (auto &e : *v.asArray())
    {
      if (!e.isObject())
        continue;
      auto &m = *e.asObject();
      ScriptRecord s;
      if (auto x = m.get("id"); x && x->isString())
        s.id = *x->asString();
      else
        continue;
      if (auto x = m.get("name"); x && x->isString())
        s.name = *x->asString();
      if (auto x = m.get("scriptPath"); x && x->isString())
        s.scriptPath = *x->asString();
      if (auto x = m.get("keyFile"); x && x->isString())
        s.keyFile = *x->asString();
      if (auto x = m.get("keyLabel"); x && x->isString())
        s.keyLabel = *x->asString();
      s.permissions = readStringArray(m.get("permissions"));
      if (auto x = m.get("startupFunction"); x && x->isString())
        s.startupFunction = *x->asString();
      if (auto x = m.get("icon"); x && x->isString())
        s.icon = *x->asString();
      if (auto x = m.get("iconColor"); x && x->isNumber())
        s.iconColor = (int)x->asNumber(-1);
      out.push_back(std::move(s));
    }
  }
  catch (...)
  {
  }
  return out;
}

void ScriptStore::saveScripts(const std::vector<ScriptRecord> &list)
{
  JsonArray arr;
  for (auto &s : list)
  {
    JsonObjectOrdered o;
    JsonArray perms;
    for (auto &p : s.permissions)
      perms.push_back(JsonValue(p));
    o.items = {{"id", s.id},
               {"name", s.name},
               {"scriptPath", s.scriptPath},
               {"keyFile", s.keyFile.empty() ? JsonValue(JsonNull{}) : JsonValue(s.keyFile)},
               {"keyLabel", s.keyLabel.empty() ? JsonValue(JsonNull{}) : JsonValue(s.keyLabel)},
               {"permissions", JsonValue(perms)},
               {"startupFunction", s.startupFunction},
               {"icon", s.icon},
               {"iconColor", (long long)s.iconColor}};
    arr.push_back(o);
  }
  writeFile(scriptsPath(), Json::write(arr));
}

TuxJsSettings ScriptStore::loadSettings()
{
  TuxJsSettings s;
  const std::string txt = readFile(settingsPath());
  if (txt.empty())
    return s;
  try
  {
    JsonValue v = Json::parse(txt);
    if (!v.isObject())
      return s;
    auto &m = *v.asObject();
    if (auto x = m.get("language"); x && x->isString())
      s.language = *x->asString();
    if (auto x = m.get("json5"); x && x->isBool())
      s.json5 = *x->asBool();
    if (auto x = m.get("mainWindow"); x && x->isObject())
    {
      auto &w = *x->asObject();
      auto get = [&](const char *n) {
        auto it = w.get(n);
        return (it && it->isNumber()) ? (int)it->asNumber(0) : 0;
      };
      s.mainWindow.x = get("x");
      s.mainWindow.y = get("y");
      s.mainWindow.w = get("w");
      s.mainWindow.h = get("h");
      if (auto v2 = w.get("valid"); v2 && v2->isBool())
        s.mainWindow.valid = *v2->asBool();
      else
        s.mainWindow.valid = (s.mainWindow.w > 0 && s.mainWindow.h > 0);
    }
    if (auto x = m.get("scriptWindows"); x && x->isObject())
    {
      for (auto &kv : x->asObject()->items)
      {
        if (!kv.second.isObject())
          continue;
        auto &w = *kv.second.asObject();
        auto get = [&](const char *n) {
          auto it = w.get(n);
          return (it && it->isNumber()) ? (int)it->asNumber(0) : 0;
        };
        WindowPosition wp;
        wp.x = get("x");
        wp.y = get("y");
        wp.w = get("w");
        wp.h = get("h");
        if (auto v2 = w.get("valid"); v2 && v2->isBool())
          wp.valid = *v2->asBool();
        else
          wp.valid = (wp.w > 0 && wp.h > 0);
        s.scriptWindows[kv.first] = wp;
      }
    }
  }
  catch (...)
  {
  }
  return s;
}

void ScriptStore::saveSettings(const TuxJsSettings &s)
{
  JsonObjectOrdered w;
  w.items = {{"x", (long long)s.mainWindow.x}, {"y", (long long)s.mainWindow.y}, {"w", (long long)s.mainWindow.w}, {"h", (long long)s.mainWindow.h}, {"valid", s.mainWindow.valid}};
  JsonObjectOrdered sw;
  for (auto &kv : s.scriptWindows)
  {
    JsonObjectOrdered p;
    p.items = {{"x", (long long)kv.second.x}, {"y", (long long)kv.second.y}, {"w", (long long)kv.second.w}, {"h", (long long)kv.second.h}, {"valid", kv.second.valid}};
    sw.set(kv.first, JsonValue(p));
  }
  JsonObjectOrdered o;
  o.items = {{"language", s.language}, {"json5", s.json5}, {"mainWindow", w}, {"scriptWindows", JsonValue(sw)}};
  writeFile(settingsPath(), Json::write(o));
}

static std::string sanitizeKeyName(const std::string &in)
{
  std::string base = std::filesystem::path(in).filename().string();
  std::string out;
  out.reserve(base.size());
  for (unsigned char c : base)
  {
    if (std::isalnum(c) || c == '.' || c == '_' || c == '-')
      out.push_back((char)c);
    else if (c == ' ')
      out.push_back('_');
    else
      out.push_back('_');
  }
  while (!out.empty() && out.front() == '.')
    out.erase(out.begin());
  while (!out.empty() && out.back() == '.')
    out.pop_back();
  if (out.size() > 80)
    out.resize(80);
  if (out == "." || out == "..")
    out.clear();
  return out;
}

static std::string uniqueKeyName(const std::string &keysDir, const std::string &name)
{
  namespace fs = std::filesystem;
  fs::path p(name);
  std::string ext = p.extension().string();
  std::string stem = p.stem().string();
  if (stem.empty())
    stem = "key";
  for (int i = 2; i < 10000; ++i)
  {
    std::string cand = stem + "_" + std::to_string(i) + ext;
    std::error_code ec;
    if (!fs::exists(fs::path(keysDir) / cand, ec))
      return cand;
  }
  return stem + "_" + ScriptStore::makeId().substr(0, 6) + ext;
}

ScriptStore::KeyImportCheck ScriptStore::checkKeyImport(const std::string &path)
{
  namespace fs = std::filesystem;
  std::string data = readFile(path);
  if (data.empty())
    throw std::runtime_error("Cannot read key file");
  if (data.size() > 65536)
    throw std::runtime_error("Key file too big");
  if (data.find("PRIVATE KEY") == std::string::npos)
    throw std::runtime_error("Not a private key");
  KeyImportCheck r;
  r.baseName = sanitizeKeyName(fs::path(path).filename().string());
  if (r.baseName.empty())
    r.baseName = "key";
  std::error_code ec;
  const fs::path dest = fs::path(keysDir()) / r.baseName;
  r.exists = fs::exists(dest, ec) && !ec;
  if (r.exists)
  {
    const std::string existing = readFile(dest.string());
    r.sameContent = (!existing.empty() && existing == data);
    r.suggestedName = r.sameContent ? r.baseName : uniqueKeyName(keysDir(), r.baseName);
  }
  else
  {
    r.sameContent = false;
    r.suggestedName = r.baseName;
  }
  return r;
}

ScriptStore::KeyImportResult ScriptStore::commitKeyImport(const std::string &path, const std::string &chosenName, bool reuseExisting)
{
  namespace fs = std::filesystem;
  std::string data = readFile(path);
  if (data.empty())
    throw std::runtime_error("Cannot read key file");
  if (data.size() > 65536)
    throw std::runtime_error("Key file too big");
  if (data.find("PRIVATE KEY") == std::string::npos)
    throw std::runtime_error("Not a private key");

  std::string name = sanitizeKeyName(chosenName);
  if (name.empty())
    name = sanitizeKeyName(fs::path(path).filename().string());
  if (name.empty())
    name = "key";
  if (name.find('/') != std::string::npos || name.find('\\') != std::string::npos || name.find("..") != std::string::npos)
    throw std::runtime_error("Invalid key name");

  const fs::path dest = fs::path(keysDir()) / name;
  std::error_code ec;
  const bool exists = fs::exists(dest, ec) && !ec;
  if (exists)
  {
    const std::string existing = readFile(dest.string());
    const bool same = (!existing.empty() && existing == data);
    if (same)
    {
      // Reuse the key already present (user confirmed in UI).
      return {name, name, true};
    }
    if (reuseExisting)
    {
      throw std::runtime_error("A different key with this name already exists");
    }
    throw std::runtime_error("A different key with this name already exists");
  }

  std::error_code ec2;
  fs::create_directories(fs::path(keysDir()), ec2);
  if (!writeFile(dest.string(), data))
    throw std::runtime_error("Cannot write key file");
  return {name, name, false};
}

std::pair<std::string, std::string> ScriptStore::importKeyFile(const std::string &path)
{
  auto chk = checkKeyImport(path);
  // Compat without UI: reuse if identical, else auto-suffix.
  if (chk.exists && chk.sameContent)
  {
    auto r = commitKeyImport(path, chk.baseName, true);
    return {r.name, r.label};
  }
  auto r = commitKeyImport(path, chk.suggestedName, false);
  return {r.name, r.label};
}
void ScriptStore::deleteKey(const std::string &name)
{
  if (name.find('/') != std::string::npos || name.find('\\') != std::string::npos || name.find("..") != std::string::npos)
    return;
  std::error_code ec;
  fs::remove((fs::path(keysDir()) / name).string(), ec);
}
std::string ScriptStore::duplicateKey(const std::string &name)
{
  // Keys are reusable: keep the same key (no copy).
  if (name.find('/') != std::string::npos || name.find('\\') != std::string::npos || name.find("..") != std::string::npos)
    return {};
  std::error_code ec;
  if (fs::exists(fs::path(keysDir()) / name, ec) && !ec)
    return name;
  return {};
}
static bool isInsideDir(const fs::path &p, const fs::path &dir)
{
  std::error_code ec;
  auto ap = fs::weakly_canonical(p, ec);
  if (ec)
  {
    ec.clear();
    ap = fs::absolute(p, ec);
  }
  auto ad = fs::weakly_canonical(dir, ec);
  if (ec)
  {
    ec.clear();
    ad = fs::absolute(dir, ec);
  }
  auto sit = ap.begin();
  auto dit = ad.begin();
  for (; dit != ad.end(); ++dit, ++sit)
  {
    if (sit == ap.end() || *sit != *dit)
      return false;
  }
  return true;
}

std::string ScriptStore::importScriptFile(const std::string &path)
{
  std::string data = readFile(path);
  if (data.empty())
    throw std::runtime_error("Cannot read script file");
  std::error_code ec;
  // Déjà dans le magasin => ne pas recopier.
  if (isInsideDir(fs::path(path), fs::path(scriptsDir())))
    return fs::path(path).lexically_normal().string();
  std::string base = fs::path(path).filename().string();
  if (base.empty())
    base = "script.js";
  fs::path dest = fs::path(scriptsDir()) / base;
  if (fs::exists(dest))
  {
    std::string stem = fs::path(base).stem().string();
    std::string ext = fs::path(base).extension().string();
    dest = fs::path(scriptsDir()) / (stem + "-" + genId().substr(0, 8) + ext);
  }
  if (!writeFile(dest.string(), data))
    throw std::runtime_error("Cannot copy script into store");
  return dest.string();
}

void ScriptStore::gc(const std::vector<ScriptRecord> &scripts)
{
  std::error_code ec;
  // scripts
  {
    std::vector<std::string> used;
    for (auto &s : scripts)
      if (isInsideDir(fs::path(s.scriptPath), fs::path(scriptsDir())))
        used.push_back(fs::weakly_canonical(s.scriptPath, ec).string());
    for (auto &e : fs::directory_iterator(scriptsDir(), ec))
    {
      if (!e.is_regular_file())
        continue;
      auto p = fs::weakly_canonical(e.path(), ec).string();
      if (std::find(used.begin(), used.end(), p) == used.end())
        fs::remove(e.path(), ec);
    }
  }
  // keys
  {
    std::vector<std::string> used;
    for (auto &s : scripts)
      if (!s.keyFile.empty())
        used.push_back(s.keyFile);
    for (auto &e : fs::directory_iterator(keysDir(), ec))
    {
      if (!e.is_regular_file())
        continue;
      auto name = e.path().filename().string();
      if (std::find(used.begin(), used.end(), name) == used.end())
        fs::remove(e.path(), ec);
    }
  }
}

std::vector<std::string> ScriptStore::listIcons() const
{
  std::vector<std::string> out;
  std::error_code ec;
  for (auto &e : fs::directory_iterator(iconsDir(), ec))
  {
    if (!e.is_regular_file())
      continue;
    auto ext = e.path().extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".svg")
      out.push_back(e.path().stem().string());
  }
  std::sort(out.begin(), out.end());
  out.erase(std::unique(out.begin(), out.end()), out.end());
  return out;
}

std::string ScriptStore::importIconFile(const std::string &path)
{
  std::string data = readFile(path);
  if (data.empty())
    throw std::runtime_error("Cannot read icon file");
  std::string base = fs::path(path).stem().string();
  if (base.empty())
    base = "icon";
  // sanitize
  std::string safe;
  for (char c : base)
  {
    if (std::isalnum((unsigned char)c) || c == '-' || c == '_' || c == '.')
      safe.push_back(c);
  }
  if (safe.empty())
    safe = "icon";
  std::string ext = fs::path(path).extension().string();
  std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return (char)std::tolower(c); });
  if (ext != ".png" && ext != ".jpg" && ext != ".jpeg" && ext != ".svg")
    ext = ".png";
  fs::path dest = fs::path(iconsDir()) / (safe + ext);
  if (fs::exists(dest))
    dest = fs::path(iconsDir()) / (safe + "-" + genId().substr(0, 6) + ext);
  if (!writeFile(dest.string(), data))
    throw std::runtime_error("Cannot copy icon");
  return dest.stem().string();
}

} // namespace sm
