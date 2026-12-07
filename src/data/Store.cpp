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
    return (fs::path(homeDir()) / ".config" / "tuxssh").string();
}

TuxSshStore::TuxSshStore(std::string dir) {
    if (dir.empty()) dir = defaultBaseDir();
    baseDir = dir;
    // Lecture seule côté TuxedoJS : on ne crée pas le store, mais on tolère son absence.
}

std::string TuxSshStore::keysDir() const { return (fs::path(baseDir) / "keys").string(); }
std::string TuxSshStore::profilesPath() const { return (fs::path(baseDir) / "profiles.json").string(); }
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

std::vector<SshProfileRecord> TuxSshStore::loadProfiles() const {
    std::vector<SshProfileRecord> out;
    const std::string txt = readFile(profilesPath());
    if (txt.empty()) return out;
    try {
        JsonValue v = Json::parse(txt);
        if (!v.isArray()) return out;
        for (auto& e : *v.asArray()) {
            if (!e.isObject()) continue;
            auto& m = *e.asObject();
            SshProfileRecord p;
            if (auto x = m.get("id"); x && x->isString()) p.id = *x->asString(); else continue;
            if (auto x = m.get("name"); x && x->isString()) p.name = *x->asString();
            if (auto x = m.get("host"); x && x->isString()) p.host = *x->asString();
            if (auto x = m.get("port"); x && x->isNumber()) p.port = (int)x->asNumber(22);
            if (auto x = m.get("user"); x && x->isString()) p.user = *x->asString();
            if (auto x = m.get("useKey"); x && x->isBool()) p.useKey = *x->asBool();
            if (auto x = m.get("keyFile"); x && x->isString()) p.keyFile = *x->asString();
            if (auto x = m.get("keyLabel"); x && x->isString()) p.keyLabel = *x->asString();
            if (auto x = m.get("startCommand"); x && x->isString()) p.startCommand = *x->asString();
            out.push_back(std::move(p));
        }
    } catch (...) {
        // Profil illisible : on renvoie ce qu'on a (plutôt que planter le runtime JS).
    }
    return out;
}

std::optional<SshProfileRecord> TuxSshStore::findProfile(const std::string& id) const {
    for (auto& p : loadProfiles()) {
        if (p.id == id) return p;
    }
    return std::nullopt;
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
    if (name.empty() || name.find('/') != std::string::npos || name.find('\\') != std::string::npos) {
        throw std::runtime_error("Invalid key name");
    }
    const std::string p = (fs::path(keysDir()) / name).string();
    const std::string d = readFile(p);
    if (d.empty()) throw std::runtime_error("Key file missing");
    return d;
}

} // namespace sm
