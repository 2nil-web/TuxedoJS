#include "data/Store.h"
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace fs = std::filesystem;
namespace sm {

static std::string homeDir() {
#if defined(_WIN32)
    if (const char* h = std::getenv("USERPROFILE"); h && *h) return h;
#endif
    if (const char* h = std::getenv("HOME"); h && *h) return h;
    return ".";
}

std::string TuxSshStore::defaultBaseDir() {
    // Keystore SSH de TuxedoJS (indépendant de TuxedoSSH).
    return (fs::path(homeDir()) / ".config" / "tuxjs").string();
}

TuxSshStore::TuxSshStore(std::string dir) {
    if (dir.empty()) dir = defaultBaseDir();
    baseDir = dir;
    // Pas de création forcée ici (lecture côté runtime).
}

std::string TuxSshStore::keysDir() const { return (fs::path(baseDir) / "keys").string(); }
std::string TuxSshStore::knownHostsPath() const { return (fs::path(baseDir) / "known_hosts.json").string(); }

std::string TuxSshStore::readFile(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return {};
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

void TuxSshStore::writeFile(const std::string& path, const std::string& content) {
    std::error_code ec;
    fs::create_directories(fs::path(path).parent_path(), ec);
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f) throw std::runtime_error("Cannot write file: " + path);
    f << content;
}

bool TuxSshStore::validKeyName(const std::string& name) {
    if (name.empty()) return false;
    if (name.find('/') != std::string::npos || name.find('\\') != std::string::npos) return false;
    if (name.find("..") != std::string::npos) return false;
    return true;
}

std::vector<TuxSshStore::KeyInfo> TuxSshStore::listKeys() const {
    std::vector<KeyInfo> out;
    std::error_code ec;
    for (auto& e : fs::directory_iterator(keysDir(), ec)) {
        if (!e.is_regular_file(ec)) continue;
        KeyInfo k;
        k.id = e.path().filename().string();
        k.label = k.id; // pas de métadonnées séparées pour l'instant
        out.push_back(std::move(k));
    }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b){ return a.id < b.id; });
    return out;
}

bool TuxSshStore::hasKey(const std::string& name) const {
    if (!validKeyName(name)) return false;
    std::error_code ec;
    return fs::exists(fs::path(keysDir()) / name, ec) && !ec;
}

std::map<std::string, std::string> TuxSshStore::readKnownHosts() const {
    std::map<std::string, std::string> m;
    const std::string txt = readFile(knownHostsPath());
    if (txt.empty()) return m;
    try {
        JsonValue v = Json::parse(txt);
        if (v.isObject()) {
            for (auto& kv : v.asObject()->items)
                if (kv.second.isString()) m[kv.first] = *kv.second.asString();
        }
    } catch (...) {}
    return m;
}

void TuxSshStore::writeKnownHosts(const std::map<std::string, std::string>& m) const {
    JsonObjectOrdered o;
    for (auto& kv : m) o.items.push_back({kv.first, kv.second});
    writeFile(knownHostsPath(), Json::write(o));
}

std::string TuxSshStore::knownHost(const std::string& hostPort) const {
    auto m = readKnownHosts();
    auto it = m.find(hostPort);
    return it == m.end() ? std::string() : it->second;
}

void TuxSshStore::saveKnownHost(const std::string& hostPort, const std::string& value) const {
    auto m = readKnownHosts();
    m[hostPort] = value;
    writeKnownHosts(m);
}

std::string TuxSshStore::readKey(const std::string& name) const {
    if (!validKeyName(name)) throw std::runtime_error("Invalid key name");
    const std::string p = (fs::path(keysDir()) / name).string();
    const std::string d = readFile(p);
    if (d.empty()) throw std::runtime_error("Key file missing");
    return d;
}

} // namespace sm
