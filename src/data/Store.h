#pragma once
#include "core/Json.h"
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace sm {

// Magasin local SSH de TuxedoJS (indépendant de TuxedoSSH).
// Stocke les clés privées importées et le known_hosts local.
// Aucune clé privée / secret n'est exposé au JS ; seul un identifiant (id/nom) transite.
class TuxSshStore {
public:
    explicit TuxSshStore(std::string dir = {});

    std::string baseDir;
    std::string keysDir() const;
    std::string knownHostsPath() const;

    struct KeyInfo {
        std::string id;    // nom de fichier dans keys/
        std::string label; // label d'affichage (dérivé du nom de fichier)
    };

    std::vector<KeyInfo> listKeys() const;
    bool hasKey(const std::string& name) const;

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
    static bool validKeyName(const std::string& name);
};

} // namespace sm
