#pragma once
#include "core/Json.h"
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace sm {

struct SshProfileRecord {
    std::string id;
    std::string name;
    std::string host;
    std::string user;
    std::string keyFile;   // nom de fichier dans <baseDir>/keys (jamais exposé au JS)
    std::string keyLabel;
    std::string startCommand;
    int port = 22;
    bool useKey = false;

    std::string displayName() const { return name.empty() ? host : name; }
};

// Store compatible TuxedoSSH (.3) : partage le même répertoire par défaut
// (%USERPROFILE%/.config/tuxssh sous Windows) pour réutiliser profils/clés/known_hosts.
// Aucune clé privée n'est exposée au JS ; seul profileId transite.
class TuxSshStore {
public:
    explicit TuxSshStore(std::string dir = {});

    std::string baseDir;
    std::string keysDir() const;
    std::string profilesPath() const;
    std::string knownHostsPath() const;

    std::vector<SshProfileRecord> loadProfiles() const;
    std::optional<SshProfileRecord> findProfile(const std::string& id) const;

    std::map<std::string, std::string> readKnownHosts() const;
    void writeKnownHosts(const std::map<std::string, std::string>& m) const;
    std::string knownHost(const std::string& hostPort) const;
    void saveKnownHost(const std::string& hostPort, const std::string& value) const;

    // Lit la clé privée (PEM) depuis le keystore local. Usage interne uniquement.
    std::string readKey(const std::string& name) const;

    static std::string defaultBaseDir();

private:
    static std::string readFile(const std::string& path);
    static void writeFile(const std::string& path, const std::string& content);
};

} // namespace sm
