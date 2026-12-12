#pragma once
#include "core/Json.h"
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace sm {

struct ScriptRecord {
    std::string id;
    std::string name;
    std::string scriptPath;      // chemin du fichier .js (copié dans le magasin ou externe)
    std::string keyFile;         // nom dans <baseDir>/keys (optionnel)
    std::string keyLabel;
    std::vector<std::string> permissions; // ex: ssh.connect, ssh.exec, net.wol
    std::string startupFunction; // vide => main() si présente, sinon événements render
    std::string icon;
    int iconColor = -1;

    std::string displayName() const;
};

struct WindowPosition {
    int x = 0, y = 0, w = 0, h = 0;
    bool valid = false;
};

struct TuxJsSettings {
    std::string language = "system";
    bool json5 = false;
    WindowPosition mainWindow;
    std::map<std::string, WindowPosition> scriptWindows;
};

struct ScriptWindowPos {
    std::string scriptId;
    WindowPosition pos;
};

class ScriptStore {
public:
    explicit ScriptStore(std::string dir = {});
    std::string dir() const { return baseDir; }

    std::vector<ScriptRecord> loadScripts();
    void saveScripts(const std::vector<ScriptRecord>& list);
    TuxJsSettings loadSettings();
    void saveSettings(const TuxJsSettings& s);

    struct KeyImportCheck {
        std::string baseName;     // nom de fichier original (basename)
        std::string suggestedName; // nom proposé (peut être suffixé)
        bool exists = false;      // un fichier du même nom existe déjà
        bool sameContent = false; // même contenu que l'existant
    };
    struct KeyImportResult {
        std::string name;  // nom du fichier dans le keystore (= keyId)
        std::string label; // libellé d'affichage
        bool reused = false;
    };

    KeyImportCheck checkKeyImport(const std::string& path);
    KeyImportResult commitKeyImport(const std::string& path, const std::string& chosenName, bool reuseExisting);
    // Compat: importe en gardant le nom original; en cas de conflit contenu différent, suffixe automatique.
    std::pair<std::string,std::string> importKeyFile(const std::string& path);
    void deleteKey(const std::string& name);
    std::string duplicateKey(const std::string& name);

    // Copie un script dans le magasin et renvoie le chemin destination.
    std::string importScriptFile(const std::string& path);
    // Supprime les scripts/clés copiés dans le magasin qui ne sont plus référencés.
    void gc(const std::vector<ScriptRecord>& scripts);

    // Icônes (PNG) stockées dans <baseDir>/icons, nom sans extension utilisé dans le script.
    std::string iconsDir() const;
    std::vector<std::string> listIcons() const;
    std::string importIconFile(const std::string& path); // retourne le nom (sans extension)

    static std::string defaultBaseDir();
    static std::vector<std::string> knownPermissions();
    static std::string makeId();

private:
    std::string baseDir;
    std::string keysDir() const;
    std::string scriptsDir() const;
    std::string scriptsPath() const;
    std::string settingsPath() const;
    static std::string readFile(const std::string& path);
    static bool writeFile(const std::string& path, const std::string& content);
    static std::string genId();
};

} // namespace sm

