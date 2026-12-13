#pragma once

#include <string>
#include <vector>

namespace sm {

// Interface IPv4 locale (hors loopback), utilisee pour savoir si une cible
// se trouve sur le meme reseau que la machine qui execute le script.
struct LocalInterface {
    std::string address;    // ex. "192.168.1.3"
    std::string netmask;    // ex. "255.255.255.0"
    std::string broadcast;  // ex. "192.168.1.255"
    int prefix = 0;         // ex. 24
};

std::vector<LocalInterface> listLocalInterfaces();

} // namespace sm
