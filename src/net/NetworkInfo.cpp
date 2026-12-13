#include "net/NetworkInfo.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#else
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <cstdint>
#include <cstring>
#include <utility>

namespace sm {

namespace {

int prefixFromMask(std::uint32_t maskNetworkOrder) {
    const std::uint32_t mask = ntohl(maskNetworkOrder);
    int bits = 0;
    for (int i = 31; i >= 0; --i) {
        if (mask & (std::uint32_t(1) << i)) ++bits;
        else break;
    }
    return bits;
}

std::string ipv4ToString(std::uint32_t addrNetworkOrder) {
    char buf[INET_ADDRSTRLEN] = {};
    in_addr addr{};
    addr.s_addr = addrNetworkOrder;
    if (!::inet_ntop(AF_INET, &addr, buf, sizeof(buf))) return {};
    return std::string(buf);
}

#ifdef _WIN32
void initWinsockOnce() {
    static bool done = false;
    if (done) return;
    WSADATA data{};
    if (WSAStartup(MAKEWORD(2, 2), &data) == 0) done = true;
}
#endif

} // namespace

std::vector<LocalInterface> listLocalInterfaces() {
    std::vector<LocalInterface> out;

#ifdef _WIN32
    initWinsockOnce();

    ULONG size = 0;
    if (::GetIpAddrTable(nullptr, &size, FALSE) != ERROR_INSUFFICIENT_BUFFER || size == 0) {
        return out;
    }
    std::vector<unsigned char> buffer(size);
    auto* table = reinterpret_cast<PMIB_IPADDRTABLE>(buffer.data());
    if (::GetIpAddrTable(table, &size, FALSE) != NO_ERROR) {
        return out;
    }

    for (DWORD i = 0; i < table->dwNumEntries; ++i) {
        const MIB_IPADDRROW& row = table->table[i];
        if (row.dwAddr == 0 || row.dwMask == 0) continue;
        if ((ntohl(row.dwAddr) >> 24) == 127) continue; // loopback

        LocalInterface item;
        item.address = ipv4ToString(row.dwAddr);
        item.netmask = ipv4ToString(row.dwMask);
        item.broadcast = ipv4ToString(row.dwAddr | ~row.dwMask);
        item.prefix = prefixFromMask(row.dwMask);
        if (!item.address.empty() && !item.netmask.empty()) {
            out.push_back(std::move(item));
        }
    }
#else
    ifaddrs* ifs = nullptr;
    if (::getifaddrs(&ifs) != 0) return out;

    for (ifaddrs* it = ifs; it; it = it->ifa_next) {
        if (!it->ifa_addr || it->ifa_addr->sa_family != AF_INET) continue;
        if (!(it->ifa_flags & IFF_UP) || (it->ifa_flags & IFF_LOOPBACK)) continue;

        auto* sin = reinterpret_cast<sockaddr_in*>(it->ifa_addr);
        auto* mask = reinterpret_cast<sockaddr_in*>(it->ifa_netmask);
        const std::uint32_t addr = sin->sin_addr.s_addr;
        const std::uint32_t netmask = mask ? mask->sin_addr.s_addr : 0;
        if (addr == 0 || netmask == 0) continue;

        LocalInterface item;
        item.address = ipv4ToString(addr);
        item.netmask = ipv4ToString(netmask);
        item.broadcast = ipv4ToString(addr | ~netmask);
        item.prefix = prefixFromMask(netmask);
        if (!item.address.empty() && !item.netmask.empty()) {
            out.push_back(std::move(item));
        }
    }
    ::freeifaddrs(ifs);
#endif

    return out;
}

} // namespace sm
