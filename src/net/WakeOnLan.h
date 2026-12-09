#pragma once

#include <cstddef>
#include <string>

namespace sm {

struct WolResult {
    bool ok = false;
    std::size_t bytes = 0;
    std::string target;
    std::string mac;
};

// Envoie un paquet magique Wake-on-LAN en UDP.
// `target` peut être un broadcast (255.255.255.255), un broadcast dirigé
// (ex. 192.168.1.255) ou un nom d'hôte (ex. mafreebox.freebox.fr) : l'hôte
// est résolu en IPv4. `port` vaut 9 par défaut.
// En cas d'erreur, `ok` vaut false et `error` contient le message.
WolResult sendWakeOnLan(const std::string& mac,
                        const std::string& target,
                        int port,
                        std::string& error);

} // namespace sm
