// sendspin-link: network and system facts (netinfo.h)
#include "util/netinfo.h"

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>

#include <cstdio>
#include <cstring>

#include "util/fs.h"
#include "util/text.h"

namespace sl::net {

std::string linknet_iface() { return fs::read_word("/run/link-net.iface"); }

std::string active_iface() {
    std::string s = linknet_iface();
    if (!s.empty()) return s;
    std::string route;
    if (!fs::read_all("/proc/net/route", &route, 16384)) return {};
    // "Iface Destination Gateway Flags RefCnt Use Metric Mask ...", hex; the default route: destination and mask 0
    size_t pos = route.find('\n');                     // past the header
    while (pos != std::string::npos && pos + 1 < route.size()) {
        size_t nl = route.find('\n', pos + 1);
        std::string line = route.substr(pos + 1, nl == std::string::npos ? std::string::npos : nl - pos - 1);
        pos = nl;
        std::vector<std::string> w = words(line);
        long dst = 1, mask = 1;
        if (w.size() >= 8 && parse_long(w[1], &dst, 16) && parse_long(w[7], &mask, 16) && dst == 0 && mask == 0) return w[0];
    }
    return {};
}

uint32_t lan_ipv4(unsigned* ifindex, std::string* name) {
    std::string want = active_iface();
    ifaddrs* ifs = nullptr;
    if (getifaddrs(&ifs)) return 0;
    const ifaddrs* best = nullptr;
    int best_rank = 0;   // 3: the active interface, 2: any other, 1: the USB gadget
    for (ifaddrs* i = ifs; i; i = i->ifa_next) {
        if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || (i->ifa_flags & IFF_LOOPBACK) || !(i->ifa_flags & IFF_UP))
            continue;
        int rank = (!want.empty() && want == i->ifa_name) ? 3 : std::strncmp(i->ifa_name, "usb", 3) == 0 ? 1 : 2;
        if (rank > best_rank) {
            best = i;
            best_rank = rank;
        }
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

std::string lan_ipv4_str() {
    uint32_t a = lan_ipv4();
    if (!a) return {};
    char b[INET_ADDRSTRLEN];
    in_addr ia{a};
    return inet_ntop(AF_INET, &ia, b, sizeof b) ? b : "";
}

bool lan_online() {
    ifaddrs* ifs = nullptr;
    if (getifaddrs(&ifs)) return false;
    bool on = false;
    for (ifaddrs* i = ifs; i && !on; i = i->ifa_next)
        on = i->ifa_addr && i->ifa_addr->sa_family == AF_INET && (i->ifa_flags & IFF_UP) && (i->ifa_flags & IFF_RUNNING) &&
             (std::strncmp(i->ifa_name, "eth", 3) == 0 || std::strncmp(i->ifa_name, "wlan", 4) == 0);
    freeifaddrs(ifs);
    return on;
}

bool mac(const std::string& iface, uint8_t out[6]) {
    if (iface.empty() || iface.find('/') != std::string::npos) return false;
    std::string s = fs::read_word("/sys/class/net/" + iface + "/address");
    // "aa:bb:cc:dd:ee:ff"
    if (s.size() != 17) return false;
    unsigned any = 0;
    for (int i = 0; i < 6; i++) {
        int h = hex_digit(s[3 * i]), l = hex_digit(s[3 * i + 1]);
        if (h < 0 || l < 0 || (i < 5 && s[3 * i + 2] != ':')) return false;
        out[i] = static_cast<uint8_t>(h << 4 | l);
        any |= out[i];
    }
    return any != 0;
}

std::string device_mac() {
    uint8_t m[6];
    bool ok = mac("eth0", m);
    if (!ok) {
        ifaddrs* ifs = nullptr;
        if (!getifaddrs(&ifs)) {
            for (ifaddrs* i = ifs; i && !ok; i = i->ifa_next)
                if (!(i->ifa_flags & IFF_LOOPBACK)) ok = mac(i->ifa_name, m);
            freeifaddrs(ifs);
        }
    }
    if (!ok) return "02:00:00:00:00:01";
    char b[18];
    std::snprintf(b, sizeof b, "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
    return b;
}

long uptime_s() { return static_cast<long>(fs::read_double("/proc/uptime", 0)); }

}  // namespace sl::net
