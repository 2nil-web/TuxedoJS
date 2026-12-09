#include "net/WakeOnLan.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <cerrno>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace sm {

namespace {

std::string normalizeMac(const std::string& input) {
    std::string out;
    out.reserve(12);
    for (unsigned char c : input) {
        if (c == ':' || c == '-' || c == '.' || c == ' ' || c == '\t') continue;
        if (!std::isxdigit(c)) return {};
        out.push_back((char)std::toupper(c));
    }
    if (out.size() != 12) return {};
    return out;
}

std::vector<unsigned char> buildMagicPacket(const std::string& hex) {
    std::vector<unsigned char> packet;
    packet.reserve(6 + 16 * 6);
    for (int i = 0; i < 6; ++i) packet.push_back(0xFF);
    for (int repeat = 0; repeat < 16; ++repeat) {
        for (std::size_t i = 0; i < hex.size(); i += 2) {
            unsigned int byte = 0;
            std::sscanf(hex.substr(i, 2).c_str(), "%2x", &byte);
            packet.push_back((unsigned char)byte);
        }
    }
    return packet;
}

#ifdef _WIN32
void initWinsockOnce() {
    static bool done = false;
    static std::mutex mtx;
    std::lock_guard<std::mutex> lock(mtx);
    if (done) return;
    WSADATA data{};
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0) return;
    done = true;
}
#endif

std::string resolveHost(const std::string& host) {
    if (host.empty()) return {};
    // Fast path: already an IPv4 literal.
    in_addr literal{};
    if (::inet_pton(AF_INET, host.c_str(), &literal) == 1) return host;

    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    hints.ai_protocol = IPPROTO_UDP;
    addrinfo* res = nullptr;
    if (::getaddrinfo(host.c_str(), nullptr, &hints, &res) != 0 || !res) return {};
    char buf[INET_ADDRSTRLEN] = {};
    for (addrinfo* p = res; p; p = p->ai_next) {
        if (p->ai_family != AF_INET || !p->ai_addr) continue;
        auto* sin = reinterpret_cast<sockaddr_in*>(p->ai_addr);
        if (::inet_ntop(AF_INET, &sin->sin_addr, buf, sizeof(buf))) {
            ::freeaddrinfo(res);
            return std::string(buf);
        }
    }
    ::freeaddrinfo(res);
    return {};
}

} // namespace

WolResult sendWakeOnLan(const std::string& mac,
                        const std::string& broadcast,
                        int port,
                        std::string& error) {
    WolResult result;
    error.clear();

    const std::string hex = normalizeMac(mac);
    if (hex.empty()) {
        error = "Adresse MAC invalide (attendu AA:BB:CC:DD:EE:FF)";
        return result;
    }
    if (port < 1 || port > 65535) {
        error = "Port UDP invalide";
        return result;
    }

    const std::vector<unsigned char> packet = buildMagicPacket(hex);

#ifdef _WIN32
    initWinsockOnce();
    SOCKET sock = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock == INVALID_SOCKET) {
        error = "Impossible de créer le socket UDP";
        return result;
    }
    BOOL enabled = TRUE;
    ::setsockopt(sock, SOL_SOCKET, SO_BROADCAST, (const char*)&enabled, sizeof(enabled));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons((unsigned short)port);
    addr.sin_addr.s_addr = htonl(INADDR_BROADCAST);
    if (!broadcast.empty() && broadcast != "255.255.255.255") {
        const std::string ip = resolveHost(broadcast);
        if (ip.empty()) {
            ::closesocket(sock);
            error = "Adresse cible invalide ou non résolue: " + broadcast;
            return result;
        }
        if (::inet_pton(AF_INET, ip.c_str(), &addr.sin_addr) != 1) {
            ::closesocket(sock);
            error = "Adresse cible invalide: " + broadcast;
            return result;
        }
    }
    int sent = ::sendto(sock, (const char*)packet.data(), (int)packet.size(), 0,
                        (const sockaddr*)&addr, sizeof(addr));
    if (sent < 0) {
        error = "Échec sendto UDP: " + std::to_string(WSAGetLastError());
        ::closesocket(sock);
        return result;
    }
    ::closesocket(sock);
#else
    int sock = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock < 0) {
        error = "Impossible de créer le socket UDP";
        return result;
    }
    int enabled = 1;
    ::setsockopt(sock, SOL_SOCKET, SO_BROADCAST, &enabled, sizeof(enabled));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons((unsigned short)port);
    addr.sin_addr.s_addr = htonl(INADDR_BROADCAST);
    if (!broadcast.empty() && broadcast != "255.255.255.255") {
        const std::string ip = resolveHost(broadcast);
        if (ip.empty()) {
            ::close(sock);
            error = "Adresse cible invalide ou non résolue: " + broadcast;
            return result;
        }
        if (::inet_pton(AF_INET, ip.c_str(), &addr.sin_addr) != 1) {
            ::close(sock);
            error = "Adresse cible invalide: " + broadcast;
            return result;
        }
    }
    ssize_t sent = ::sendto(sock, packet.data(), packet.size(), 0,
                            (const sockaddr*)&addr, sizeof(addr));
    if (sent < 0) {
        error = std::string("Échec sendto UDP: ") + std::strerror(errno);
        ::close(sock);
        return result;
    }
    ::close(sock);
#endif

    result.ok = true;
    result.bytes = packet.size();
    result.target = broadcast.empty() ? std::string("255.255.255.255") : broadcast;
    result.mac = hex;
    return result;
}

} // namespace sm
