// sendspin-link: network and system facts (netinfo.h)
#include "util/netinfo.h"

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>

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

uint32_t lan_ipv4(unsigned* ifindex, std::string* name, uint32_t* netmask) {
    std::string want = active_iface();
    ifaddrs* ifs = nullptr;
    if (getifaddrs(&ifs)) return 0;
    const ifaddrs* best = nullptr;
    int best_rank = 0;   // 3: the active interface, 2: any other, 1: the USB gadget
    for (ifaddrs* i = ifs; i; i = i->ifa_next) {
        if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || (i->ifa_flags & IFF_LOOPBACK) || !(i->ifa_flags & IFF_UP))
            continue;
        // (the setup access point's ap0 is no LAN: its address is never announced)
        if (std::strncmp(i->ifa_name, "ap", 2) == 0) continue;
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
        if (netmask)
            *netmask = best->ifa_netmask ? reinterpret_cast<const sockaddr_in*>(best->ifa_netmask)->sin_addr.s_addr : 0xffffffffu;
    }
    freeifaddrs(ifs);
    return a;
}

bool lan_overlaps_setup_ap() {
    uint32_t mask_n = 0;
    const uint32_t a_n = lan_ipv4(nullptr, nullptr, &mask_n);
    if (!a_n) return false;
    const uint32_t a = ntohl(a_n), mask = ntohl(mask_n);
    // two networks overlap when each one's prefix, under the shorter of the two masks, is the same
    const uint32_t m = mask & SETUP_AP_MASK;
    return (a & m) == (SETUP_AP_NET & m);
}

std::string lan_ipv4_str() {
    uint32_t a = lan_ipv4();
    if (!a) return {};
    char b[INET_ADDRSTRLEN];
    in_addr ia{a};
    return inet_ntop(AF_INET, &ia, b, sizeof b) ? b : "";
}

std::vector<std::array<uint8_t, 16>> ipv6_addrs(const std::string& iface) {
    std::vector<std::array<uint8_t, 16>> out;
    std::string text;
    if (iface.empty() || !fs::read_all("/proc/net/if_inet6", &text, 1 << 16)) return out;
    size_t at = 0;
    while (at < text.size() && out.size() < 4) {
        size_t e = text.find('\n', at);
        if (e == std::string::npos) e = text.size();
        const std::string line = text.substr(at, e - at);
        at = e + 1;
        // "<32 hex> <ifindex> <prefix length> <scope> <flags> <name>", all hex but the name
        const std::vector<std::string> w = words(line);
        if (w.size() != 6 || w[0].size() != 32 || w[5] != iface) continue;
        auto num = [](const std::string& x, unsigned long* v) {
            char* end = nullptr;
            *v = std::strtoul(x.c_str(), &end, 16);
            return !x.empty() && end && *end == 0;
        };
        unsigned long scope = 0, flags = 0;
        if (!num(w[3], &scope) || !num(w[4], &flags)) continue;
        // (scope 0: global; IFA_F_TEMPORARY 0x01, DADFAILED 0x08, DEPRECATED 0x20, TENTATIVE 0x40)
        if (scope != 0 || (flags & (0x01 | 0x08 | 0x20 | 0x40))) continue;
        const char* hex = w[0].c_str();
        std::array<uint8_t, 16> a{};
        bool ok = true;
        for (int i = 0; i < 16 && ok; i++) {
            const int h = hex_digit(hex[2 * i]), l = hex_digit(hex[2 * i + 1]);
            ok = h >= 0 && l >= 0;
            a[i] = static_cast<uint8_t>(h << 4 | l);
        }
        if (ok) out.push_back(a);
    }
    return out;
}

std::string ipv6_str(const std::array<uint8_t, 16>& a) {
    char b[INET6_ADDRSTRLEN] = "";
    return inet_ntop(AF_INET6, a.data(), b, sizeof b) ? b : "";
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

bool parse_idme_mac(std::string v, uint8_t m[6]) {
    // (as the initramfs reads it: NULs and whitespace dropped, then exactly 12 hex digits)
    std::erase_if(v, [](char c) { return c == '\0' || c == ' ' || c == '\n' || c == '\r' || c == '\t'; });
    if (v.size() != 12) return false;
    unsigned all = 0, ones = 0xff;
    for (int i = 0; i < 6; i++) {
        const int hi = hex_digit(v[2 * i]), lo = hex_digit(v[2 * i + 1]);
        if (hi < 0 || lo < 0) return false;
        m[i] = static_cast<uint8_t>(hi << 4 | lo);
        all |= m[i];
        ones &= m[i];
    }
    return all != 0 && ones != 0xff;   // (not an empty record's zeros or erased flash's ones)
}

// The unit's own Wi-Fi MAC from its IDME record (lk's copy in the device tree), which link-net gives wlan0: an Echo
// Sub's, which has no eth0, before its Wi-Fi is loaded
static bool idme_mac(uint8_t* m) {
    std::string v;
    return fs::read_all("/proc/device-tree/idme/mac_addr/value", &v, 64) && parse_idme_mac(v, m);
}

bool unit_mac(uint8_t m[6]) { return mac("eth0", m) || idme_mac(m) || mac("wlan0", m); }

std::string device_mac() {
    uint8_t m[6];
    bool ok = unit_mac(m);
    if (!ok) {   // a PC: any interface but loopback and a USB gadget's (whose MAC is new at every boot)
        ifaddrs* ifs = nullptr;
        if (!getifaddrs(&ifs)) {
            for (ifaddrs* i = ifs; i && !ok; i = i->ifa_next)
                if (!(i->ifa_flags & IFF_LOOPBACK) && std::strncmp(i->ifa_name, "usb", 3) != 0) ok = mac(i->ifa_name, m);
            freeifaddrs(ifs);
        }
    }
    if (!ok) return "02:00:00:00:00:01";
    char b[18];
    std::snprintf(b, sizeof b, "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
    return b;
}

long uptime_s() { return static_cast<long>(fs::read_double("/proc/uptime", 0)); }

int listen_tcp(uint16_t port, int backlog) {
    int one = 1, zero = 0;
    int fd = ::socket(AF_INET6, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd >= 0) {
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
        setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY, &zero, sizeof zero);
        sockaddr_in6 sa{};
        sa.sin6_family = AF_INET6;
        sa.sin6_port = htons(port);
        sa.sin6_addr = in6addr_any;
        if (::bind(fd, reinterpret_cast<sockaddr*>(&sa), sizeof sa) == 0 && ::listen(fd, backlog) == 0) return fd;
        ::close(fd);
    }
    fd = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    sockaddr_in sa{};
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    sa.sin_addr.s_addr = htonl(INADDR_ANY);
    if (::bind(fd, reinterpret_cast<sockaddr*>(&sa), sizeof sa) == 0 && ::listen(fd, backlog) == 0) return fd;
    const int e = errno;
    ::close(fd);
    errno = e;
    return -1;
}

bool from_setup_ap(const sockaddr_storage& peer) {
    // the network that counts as the access point's: its own, or the test's stand-in (read once)
    static const std::pair<uint32_t, uint32_t> net = [] {
        std::pair<uint32_t, uint32_t> n{SETUP_AP_NET, SETUP_AP_MASK};
#ifndef SL_DEVICE   // (the PC build's tests only: never on the Link)
        if (const char* t = std::getenv("SL_TEST_SETUP_AP_NET"); t && *t) {   // NOLINT(concurrency-mt-unsafe): once
            std::string s = t;
            int bits = 32;
            if (size_t sl = s.find('/'); sl != std::string::npos) {
                bits = std::atoi(s.c_str() + sl + 1);   // NOLINT(cert-err34-c): a test's own value
                s.resize(sl);
            }
            in_addr a{};
            if (inet_pton(AF_INET, s.c_str(), &a) == 1 && bits >= 0 && bits <= 32) {
                n.second = bits == 0 ? 0 : 0xffffffffu << (32 - bits);
                n.first = ntohl(a.s_addr) & n.second;
            }
        }
#endif
        return n;
    }();
#ifdef SL_DEVICE
    // with ap0 down (the access point off) no client is on it
    {
        const std::string f = fs::read_word(std::string("/sys/class/net/") + SETUP_AP_IFACE + "/flags");   // "0x1003"
        if (f.empty() || !(std::strtoul(f.c_str(), nullptr, 16) & IFF_UP)) return false;
    }
#endif
    uint32_t v4 = 0;
    if (peer.ss_family == AF_INET) {
        v4 = ntohl(reinterpret_cast<const sockaddr_in*>(&peer)->sin_addr.s_addr);
    } else if (peer.ss_family == AF_INET6) {
        const auto* s6 = reinterpret_cast<const sockaddr_in6*>(&peer);
        if (IN6_IS_ADDR_V4MAPPED(&s6->sin6_addr)) {
            std::memcpy(&v4, s6->sin6_addr.s6_addr + 12, 4);
            v4 = ntohl(v4);
        } else {
            // an IPv6 client on ap0's link (link-local, so its scope names the interface it came in on)
            const unsigned ap = if_nametoindex(SETUP_AP_IFACE);
            return ap != 0 && s6->sin6_scope_id == ap;
        }
    } else {
        return false;
    }
    return (v4 & net.second) == net.first;
}

std::string peer_str(const sockaddr_storage& sa) {
    char b[INET6_ADDRSTRLEN] = "";
    if (sa.ss_family == AF_INET) {
        inet_ntop(AF_INET, &reinterpret_cast<const sockaddr_in*>(&sa)->sin_addr, b, sizeof b);
    } else if (sa.ss_family == AF_INET6) {
        const in6_addr& a = reinterpret_cast<const sockaddr_in6*>(&sa)->sin6_addr;
        if (IN6_IS_ADDR_V4MAPPED(&a)) inet_ntop(AF_INET, a.s6_addr + 12, b, sizeof b);
        else inet_ntop(AF_INET6, &a, b, sizeof b);
    }
    return b;
}

}  // namespace sl::net
