// The LAN address to announce and show: the one on the interface link-net reports as in use
// (/run/link-net.iface), else the default route's interface, else the first interface that is not the
// USB gadget. The gadget (usb0, 192.168.7.2) has an address from the initramfs on and must never be
// announced: on Wi-Fi it sorts before wlan0, which is created later.
#pragma once
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <cstdio>
#include <cstring>
#include <string>

namespace sl {

inline std::string preferred_iface() {
    char b[IF_NAMESIZE + 2] = {};
    if (FILE* f = std::fopen("/run/link-net.iface", "r")) {
        if (!std::fgets(b, sizeof b, f)) b[0] = 0;
        std::fclose(f);
        b[std::strcspn(b, " \r\n")] = 0;
        if (b[0]) return b;
    }
    if (FILE* f = std::fopen("/proc/net/route", "r")) {   // "Iface Destination Gateway ...", hex, default = 00000000
        char line[256], name[IF_NAMESIZE + 1];
        unsigned long dst, mask;
        std::string out;
        if (std::fgets(line, sizeof line, f))             // header
            while (std::fgets(line, sizeof line, f))
                if (std::sscanf(line, "%16s %lx %*x %*x %*d %*d %*d %lx", name, &dst, &mask) == 3 && dst == 0 && mask == 0) {
                    out = name;
                    break;
                }
        std::fclose(f);
        if (!out.empty()) return out;
    }
    return {};
}

// Returns the address (network order, 0 for none); *ifindex and *name are set when found.
inline uint32_t lan_ipv4(unsigned* ifindex = nullptr, std::string* name = nullptr) {
    std::string want = preferred_iface();
    ifaddrs* ifs = nullptr;
    if (getifaddrs(&ifs)) return 0;
    const ifaddrs* best = nullptr;
    int best_rank = 0;   // 3: the preferred interface, 2: any other, 1: the USB gadget
    for (ifaddrs* i = ifs; i; i = i->ifa_next) {
        if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || (i->ifa_flags & IFF_LOOPBACK) || !(i->ifa_flags & IFF_UP)) continue;
        int rank = (!want.empty() && want == i->ifa_name) ? 3 : std::strncmp(i->ifa_name, "usb", 3) == 0 ? 1 : 2;
        if (rank > best_rank) { best = i; best_rank = rank; }
    }
    uint32_t a = 0;
    if (best && best_rank > 1) {   // the gadget alone is no LAN address
        a = reinterpret_cast<const sockaddr_in*>(best->ifa_addr)->sin_addr.s_addr;
        if (ifindex) *ifindex = if_nametoindex(best->ifa_name);
        if (name) *name = best->ifa_name;
    }
    freeifaddrs(ifs);
    return a;
}

// A network to be on, for the setup from a phone (improv.cpp): an IPv4 address on Ethernet or Wi-Fi whose link has
// a carrier (the USB gadget's is no network)
inline bool lan_online() {
    ifaddrs* ifs = nullptr;
    if (getifaddrs(&ifs)) return false;
    bool on = false;
    for (ifaddrs* i = ifs; i && !on; i = i->ifa_next)
        on = i->ifa_addr && i->ifa_addr->sa_family == AF_INET && (i->ifa_flags & IFF_UP) && (i->ifa_flags & IFF_RUNNING) &&
             (std::strncmp(i->ifa_name, "eth", 3) == 0 || std::strncmp(i->ifa_name, "wlan", 4) == 0);
    freeifaddrs(ifs);
    return on;
}

inline std::string lan_ipv4_str() {
    uint32_t a = lan_ipv4();
    if (!a) return {};
    char b[INET_ADDRSTRLEN];
    in_addr ia{a};
    return inet_ntop(AF_INET, &ia, b, sizeof b) ? b : "";
}

}  // namespace sl
