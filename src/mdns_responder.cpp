// sendspin-link: a minimal mDNS responder for _sendspin._tcp (mdns_responder.h)
#include "mdns_responder.h"

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <cerrno>
#include <cstring>

namespace {

constexpr uint16_t T_A = 1, T_PTR = 12, T_TXT = 16, T_SRV = 33, T_ANY = 255;
constexpr uint32_t TTL = 120;
const char* const SERVICE = "_sendspin._tcp.local";
const char* const ENUM = "_services._dns-sd._udp.local";

void put16(std::vector<uint8_t>& b, uint16_t v) { b.push_back(v >> 8); b.push_back(v & 0xff); }
void put32(std::vector<uint8_t>& b, uint32_t v) { put16(b, v >> 16); put16(b, v & 0xffff); }

// A dotted name as labels; the first label (an instance name) may itself hold dots only if escaped: ours do not
void put_name(std::vector<uint8_t>& b, const std::string& name) {
    size_t start = 0;
    while (start < name.size()) {
        size_t dot = name.find('.', start);
        if (dot == std::string::npos) dot = name.size();
        size_t len = dot - start;
        if (len > 63) len = 63;
        b.push_back(static_cast<uint8_t>(len));
        b.insert(b.end(), name.begin() + start, name.begin() + start + len);
        start = dot + 1;
    }
    b.push_back(0);
}

// A name from a packet (compression pointers followed, at most 16), lower-cased; false if malformed
bool read_name(const uint8_t* p, size_t n, size_t& off, std::string& out) {
    out.clear();
    size_t pos = off;
    bool jumped = false;
    for (int hops = 0; hops < 16; hops++) {
        if (pos >= n) return false;
        uint8_t len = p[pos];
        if (len == 0) { if (!jumped) off = pos + 1; return true; }
        if ((len & 0xc0) == 0xc0) {
            if (pos + 1 >= n) return false;
            if (!jumped) off = pos + 2;
            pos = static_cast<size_t>(len & 0x3f) << 8 | p[pos + 1];
            jumped = true;
            continue;
        }
        if (len > 63 || pos + 1 + len > n) return false;
        if (!out.empty()) out += '.';
        for (size_t i = 0; i < len; i++) {
            char c = static_cast<char>(p[pos + 1 + i]);
            out += (c >= 'A' && c <= 'Z') ? static_cast<char>(c + 32) : c;
        }
        pos += 1 + len;
    }
    return false;
}

std::string lower(std::string s) {
    for (auto& c : s) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
    return s;
}

uint32_t first_ipv4(unsigned* ifindex) {
    ifaddrs* ifs = nullptr;
    if (getifaddrs(&ifs)) return 0;
    uint32_t a = 0;
    for (ifaddrs* i = ifs; i; i = i->ifa_next) {
        if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || (i->ifa_flags & IFF_LOOPBACK) || !(i->ifa_flags & IFF_UP)) continue;
        a = reinterpret_cast<sockaddr_in*>(i->ifa_addr)->sin_addr.s_addr;
        *ifindex = if_nametoindex(i->ifa_name);
        break;
    }
    freeifaddrs(ifs);
    return a;
}

}  // namespace

MdnsResponder::~MdnsResponder() {
    run_.store(false);
    if (thread_.joinable()) thread_.join();
    if (fd_ >= 0) ::close(fd_);
}

bool MdnsResponder::start() {
    fd_ = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd_ < 0) { perror("mdns: socket"); return false; }
    int one = 1, ttl = 255;
    unsigned char loop = 0, mttl = 255;
    setsockopt(fd_, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
#ifdef SO_REUSEPORT
    setsockopt(fd_, SOL_SOCKET, SO_REUSEPORT, &one, sizeof one);
#endif
    sockaddr_in sa{};
    sa.sin_family = AF_INET;
    sa.sin_port = htons(5353);
    sa.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(fd_, reinterpret_cast<sockaddr*>(&sa), sizeof sa)) { perror("mdns: bind 5353"); return false; }
    setsockopt(fd_, IPPROTO_IP, IP_MULTICAST_TTL, &mttl, sizeof mttl);
    setsockopt(fd_, IPPROTO_IP, IP_MULTICAST_LOOP, &loop, sizeof loop);
    setsockopt(fd_, IPPROTO_IP, IP_TTL, &ttl, sizeof ttl);
    run_.store(true);
    thread_ = std::thread([this] { run(); });
    return true;
}

std::vector<uint8_t> MdnsResponder::packet(unsigned answers, unsigned additional, uint32_t ttl, uint16_t id) const {
    std::vector<uint8_t> b;
    std::string inst = instance_ + "." + SERVICE, host = host_ + ".local";
    auto count = [](unsigned m) { unsigned c = 0; for (unsigned v = m; v; v >>= 1) c += v & 1; return c; };
    put16(b, id);
    put16(b, 0x8400);                       // response, authoritative
    put16(b, 0);
    put16(b, static_cast<uint16_t>(count(answers)));
    put16(b, 0);
    put16(b, static_cast<uint16_t>(count(additional)));
    auto rec = [&](unsigned which) {
        switch (which) {
            case R_ENUM:
                put_name(b, ENUM); put16(b, T_PTR); put16(b, 1); put32(b, ttl);
                { std::vector<uint8_t> d; put_name(d, SERVICE); put16(b, static_cast<uint16_t>(d.size())); b.insert(b.end(), d.begin(), d.end()); }
                break;
            case R_PTR:
                put_name(b, SERVICE); put16(b, T_PTR); put16(b, 1); put32(b, ttl);
                { std::vector<uint8_t> d; put_name(d, inst); put16(b, static_cast<uint16_t>(d.size())); b.insert(b.end(), d.begin(), d.end()); }
                break;
            case R_SRV:
                put_name(b, inst); put16(b, T_SRV); put16(b, 0x8001); put32(b, ttl);
                { std::vector<uint8_t> d; put16(d, 0); put16(d, 0); put16(d, port_); put_name(d, host);
                  put16(b, static_cast<uint16_t>(d.size())); b.insert(b.end(), d.begin(), d.end()); }
                break;
            case R_TXT:
                put_name(b, inst); put16(b, T_TXT); put16(b, 0x8001); put32(b, ttl);
                { std::string kv = "path=" + path_; put16(b, static_cast<uint16_t>(kv.size() + 1));
                  b.push_back(static_cast<uint8_t>(kv.size())); b.insert(b.end(), kv.begin(), kv.end()); }
                break;
            case R_A:
                put_name(b, host); put16(b, T_A); put16(b, 0x8001); put32(b, ttl);
                put16(b, 4); { const uint8_t* a = reinterpret_cast<const uint8_t*>(&addr_); b.insert(b.end(), a, a + 4); }
                break;
        }
    };
    for (unsigned r = 1; r <= R_ENUM; r <<= 1) if (answers & r) rec(r);
    for (unsigned r = 1; r <= R_ENUM; r <<= 1) if (additional & r) rec(r);
    return b;
}

void MdnsResponder::send(const std::vector<uint8_t>& p, const void* to, unsigned tolen) {
    sockaddr_in group{};
    group.sin_family = AF_INET;
    group.sin_port = htons(5353);
    group.sin_addr.s_addr = inet_addr("224.0.0.251");
    if (!to) { to = &group; tolen = sizeof group; }
    static unsigned errors = 0;
    if (sendto(fd_, p.data(), p.size(), 0, static_cast<const sockaddr*>(to), tolen) < 0 && (++errors <= 3 || errors % 100 == 0))
        std::fprintf(stderr, "mdns: send: %s (%u)\n", std::strerror(errno), errors);
}

void MdnsResponder::announce(uint32_t ttl) {
    if (!addr_) return;
    send(packet(R_PTR | R_SRV | R_TXT | R_A | R_ENUM, 0, ttl), nullptr, 0);
}

void MdnsResponder::run() {
    using clock = std::chrono::steady_clock;
    auto next_check = clock::now();
    int announces_left = 0;
    auto next_announce = clock::now();
    const std::string inst = lower(instance_) + "." + SERVICE, host = lower(host_) + ".local";
    while (run_.load()) {
        auto now = clock::now();
        if (now >= next_check) {          // the address, every 5 s: announce a new one (twice, RFC 6762 8.3)
            next_check = now + std::chrono::seconds(5);
            unsigned ifindex = 0;
            uint32_t a = first_ipv4(&ifindex);
            if (a != addr_) {
                if (addr_ == 0 || a != 0) {
                    addr_ = a;
                    if (a) {
                        char t[INET_ADDRSTRLEN];
                        in_addr ia{a};
                        std::fprintf(stderr, "mdns: \"%s\" %s on %s.local (%s)\n", instance_.c_str(), SERVICE,
                                     host_.c_str(), inet_ntop(AF_INET, &ia, t, sizeof t));
                        ip_mreq m{};
                        m.imr_multiaddr.s_addr = inet_addr("224.0.0.251");
                        m.imr_interface.s_addr = a;
                        setsockopt(fd_, IPPROTO_IP, IP_ADD_MEMBERSHIP, &m, sizeof m);   // on that interface
                        // and send there by interface: for 224.0.0.x with an outgoing interface the kernel takes no
                        // route (Android's policy routing has none for multicast: "Network is unreachable", 2026-12-09)
                        ip_mreqn mi{};
                        mi.imr_address.s_addr = a;
                        mi.imr_ifindex = static_cast<int>(ifindex);
                        setsockopt(fd_, IPPROTO_IP, IP_MULTICAST_IF, &mi, sizeof mi);
                        announces_left = 2;
                        next_announce = now;
                    }
                } else addr_ = 0;
            }
        }
        if (announces_left > 0 && now >= next_announce) {
            announce(TTL);
            announces_left--;
            next_announce = now + std::chrono::seconds(1);
        }
        pollfd p = {fd_, POLLIN, 0};
        if (poll(&p, 1, 250) <= 0) continue;
        uint8_t buf[1500];
        sockaddr_in from{};
        socklen_t flen = sizeof from;
        ssize_t n = recvfrom(fd_, buf, sizeof buf, 0, reinterpret_cast<sockaddr*>(&from), &flen);
        if (n < 12 || !addr_) continue;
        uint16_t flags = static_cast<uint16_t>(buf[2] << 8 | buf[3]), qd = static_cast<uint16_t>(buf[4] << 8 | buf[5]);
        if (flags & 0x8000) continue;                 // a response, not a query
        unsigned answers = 0;
        bool unicast = ntohs(from.sin_port) != 5353;  // a one-shot resolver: answer it directly, its id echoed
        size_t off = 12;
        for (unsigned q = 0; q < qd && q < 32; q++) {
            std::string name;
            if (!read_name(buf, static_cast<size_t>(n), off, name) || off + 4 > static_cast<size_t>(n)) break;
            uint16_t type = static_cast<uint16_t>(buf[off] << 8 | buf[off + 1]);
            uint16_t qclass = static_cast<uint16_t>(buf[off + 2] << 8 | buf[off + 3]);
            off += 4;
            if (qclass & 0x8000) unicast = true;      // QU
            if (name == SERVICE && (type == T_PTR || type == T_ANY)) answers |= R_PTR;
            else if (name == ENUM && (type == T_PTR || type == T_ANY)) answers |= R_ENUM;
            else if (name == inst && (type == T_SRV || type == T_ANY)) answers |= R_SRV;
            else if (name == inst && (type == T_TXT || type == T_ANY)) answers |= R_TXT;
            else if (name == host && (type == T_A || type == T_ANY)) answers |= R_A;
        }
        if (!answers) continue;
        unsigned extra = 0;
        if (answers & R_PTR) extra |= R_SRV | R_TXT | R_A;
        if (answers & R_SRV) extra |= R_A;
        extra &= ~answers;
        uint16_t id = unicast ? static_cast<uint16_t>(buf[0] << 8 | buf[1]) : 0;
        auto pkt = packet(answers, extra, TTL, id);
        if (unicast) send(pkt, &from, flen);
        else send(pkt, nullptr, 0);
    }
    announce(0);   // goodbye
}
