// sendspin-link: a minimal mDNS responder (mdns_responder.h)
#include "mdns_responder.h"
#include "util/clock.h"
#include "util/fs.h"
#include "util/log.h"
#include "util/netinfo.h"
#include "util/text.h"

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

constexpr uint16_t T_A = 1, T_PTR = 12, T_TXT = 16, T_AAAA = 28, T_SRV = 33, T_NSEC = 47, T_ANY = 255;
constexpr uint32_t TTL = 120;
const char* const ENUM = "_services._dns-sd._udp.local";

void put16(std::vector<uint8_t>& b, uint16_t v) { b.push_back(v >> 8); b.push_back(v & 0xff); }
void put32(std::vector<uint8_t>& b, uint32_t v) { put16(b, v >> 16); put16(b, v & 0xffff); }

// A dotted name as labels (host and service type names: no dots inside a label)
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

// A service instance name: the instance is one label whatever it holds ("Dr. X's Link" keeps its dot,
// RFC 6763 4.3), at most 63 bytes, cut back to a whole UTF-8 character; then the service type
std::string inst_label(const std::string& instance) {
    size_t len = instance.size() > 63 ? 63 : instance.size();
    while (len > 0 && len < instance.size() && (static_cast<unsigned char>(instance[len]) & 0xc0) == 0x80) len--;
    return instance.substr(0, len);
}
void put_inst(std::vector<uint8_t>& b, const std::string& instance, const std::string& type) {
    std::string l = inst_label(instance);
    b.push_back(static_cast<uint8_t>(l.size()));
    b.insert(b.end(), l.begin(), l.end());
    put_name(b, type);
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

}  // namespace

MdnsResponder::~MdnsResponder() {
    run_.store(false);
    wake_.wake();
    if (thread_.joinable()) thread_.join();
    if (fd_ >= 0) ::close(fd_);
}

int MdnsResponder::add(Service s) {
    std::lock_guard<std::mutex> l(mu_);
    services_.push_back(std::move(s));
    reannounce_.store(true);
    wake_.wake();
    return static_cast<int>(services_.size()) - 1;
}

void MdnsResponder::set_txt(int index, std::vector<std::string> txt) {
    std::lock_guard<std::mutex> l(mu_);
    if (index < 0 || index >= static_cast<int>(services_.size()) || services_[index].txt == txt) return;
    services_[index].txt = std::move(txt);
    reannounce_.store(true);
    wake_.wake();
}

void MdnsResponder::cycle(int index) {
    cycle_req_.store(index);
    wake_.wake();
}

bool MdnsResponder::start() {
    fd_ = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd_ < 0) { LOGW("mdns", "socket: %s", sl::log::err().c_str()); return false; }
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
    if (bind(fd_, reinterpret_cast<sockaddr*>(&sa), sizeof sa)) { LOGW("mdns", "bind 5353: %s", sl::log::err().c_str()); return false; }
    setsockopt(fd_, IPPROTO_IP, IP_MULTICAST_TTL, &mttl, sizeof mttl);
    setsockopt(fd_, IPPROTO_IP, IP_MULTICAST_LOOP, &loop, sizeof loop);
    setsockopt(fd_, IPPROTO_IP, IP_TTL, &ttl, sizeof ttl);
    run_.store(true);
    thread_ = std::thread([this] { run(); });
    return true;
}

// services_ under mu_ (the caller holds it)
std::vector<uint8_t> MdnsResponder::packet(const std::vector<Rec>& answers, const std::vector<Rec>& additional,
                                           uint32_t ttl, uint16_t id, const std::vector<uint8_t>& question,
                                           uint16_t qdcount) {
    std::vector<uint8_t> b;
    const std::string host = host_ + ".local";
    put16(b, id);
    put16(b, 0x8400);                       // response, authoritative
    put16(b, question.empty() ? 0 : qdcount);
    put16(b, static_cast<uint16_t>(answers.size()));
    put16(b, 0);
    put16(b, static_cast<uint16_t>(additional.size()));
    b.insert(b.end(), question.begin(), question.end());   // (at offset 12 as in the query: its pointers still hold)
    // the unique records' class: IN with the cache-flush bit, but plain IN in a legacy unicast reply (RFC 6762 6.7: a
    // plain DNS resolver would read 0x8001 as another class)
    const uint16_t cls = question.empty() ? 0x8001 : 1;
    auto rec = [&](const Rec& r) {
        const Service* sv = r.svc >= 0 && r.svc < static_cast<int>(services_.size()) ? &services_[r.svc] : nullptr;
        std::string type = sv ? sv->type + ".local" : "";
        switch (r.kind) {
            case K_ENUM:
                put_name(b, ENUM); put16(b, T_PTR); put16(b, 1); put32(b, ttl);
                { std::vector<uint8_t> d; put_name(d, type); put16(b, static_cast<uint16_t>(d.size())); b.insert(b.end(), d.begin(), d.end()); }
                break;
            case K_PTR:
                put_name(b, type); put16(b, T_PTR); put16(b, 1); put32(b, ttl);
                { std::vector<uint8_t> d; put_inst(d, sv->instance, type); put16(b, static_cast<uint16_t>(d.size())); b.insert(b.end(), d.begin(), d.end()); }
                break;
            case K_SRV:
                put_inst(b, sv->instance, type); put16(b, T_SRV); put16(b, cls); put32(b, ttl);
                { std::vector<uint8_t> d; put16(d, 0); put16(d, 0); put16(d, sv->port); put_name(d, host);
                  put16(b, static_cast<uint16_t>(d.size())); b.insert(b.end(), d.begin(), d.end()); }
                break;
            case K_TXT: {
                put_inst(b, sv->instance, type); put16(b, T_TXT); put16(b, cls); put32(b, ttl);
                std::vector<uint8_t> d;
                for (auto& kv : sv->txt) {
                    size_t n = kv.size() > 255 ? 255 : kv.size();
                    d.push_back(static_cast<uint8_t>(n));
                    d.insert(d.end(), kv.begin(), kv.begin() + static_cast<long>(n));
                }
                if (d.empty()) d.push_back(0);
                put16(b, static_cast<uint16_t>(d.size()));
                b.insert(b.end(), d.begin(), d.end());
                break;
            }
            case K_A:
                put_name(b, host); put16(b, T_A); put16(b, cls); put32(b, ttl);
                put16(b, 4); { const uint8_t* a = reinterpret_cast<const uint8_t*>(&addr_); b.insert(b.end(), a, a + 4); }
                break;
            case K_AAAA:
                if (r.svc < 0 || r.svc >= static_cast<int>(addrs6_.size())) break;
                put_name(b, host); put16(b, T_AAAA); put16(b, cls); put32(b, ttl);
                put16(b, 16); b.insert(b.end(), addrs6_[r.svc].begin(), addrs6_[r.svc].end());
                break;
            case K_NSEC: {   // RFC 6762 6.1: the host's types, A and maybe AAAA (bitmap window 0: types 1 and 28)
                put_name(b, host); put16(b, T_NSEC); put16(b, cls); put32(b, ttl);
                std::vector<uint8_t> d;
                put_name(d, host);
                if (addrs6_.empty()) { d.push_back(0); d.push_back(1); d.push_back(0x40); }
                else { d.push_back(0); d.push_back(4); d.push_back(0x40); d.push_back(0); d.push_back(0); d.push_back(0x08); }
                put16(b, static_cast<uint16_t>(d.size()));
                b.insert(b.end(), d.begin(), d.end());
                break;
            }
        }
    };
    for (auto& r : answers) rec(r);
    for (auto& r : additional) rec(r);
    return b;
}

void MdnsResponder::send(const std::vector<uint8_t>& p, const void* to, unsigned tolen) {
    sockaddr_in group{};
    group.sin_family = AF_INET;
    group.sin_port = htons(5353);
    group.sin_addr.s_addr = inet_addr("224.0.0.251");
    if (!to) { to = &group; tolen = sizeof group; }
    static unsigned errors = 0;
    if (sendto(fd_, p.data(), p.size(), 0, static_cast<const sockaddr*>(to), tolen) >= 0) return;
    ++errors;
    if (errors <= 3 || errors % 100 == 0)
        LOGW("mdns", "send: %s (%u)", sl::log::err().c_str(), errors);
}

void MdnsResponder::host_recs(std::vector<Rec>& v) const {
    v.push_back({K_A, -1});
    for (int i = 0; i < static_cast<int>(addrs6_.size()); i++) v.push_back({K_AAAA, i});
}

std::vector<uint8_t> MdnsResponder::announce_packet(int svc, uint32_t ttl) {
    std::vector<Rec> host;
    host_recs(host);
    // with no IPv6 address, the NSEC (cache-flush, "A only") goes along: a cache drops the AAAA it had at once, not
    // after its 120 s, when the last address went (the setting turned off, the prefix withdrawn)
    if (addrs6_.empty()) host.push_back({K_NSEC, -1});
    return packet({{K_PTR, svc}, {K_SRV, svc}, {K_TXT, svc}, {K_ENUM, svc}}, host, ttl);
}

void MdnsResponder::announce(uint32_t ttl) {
    if (!addr_) return;
    std::lock_guard<std::mutex> l(mu_);
    for (int i = 0; i < static_cast<int>(services_.size()); i++)     // one packet a service: well under 1500 bytes
        if (i != withdrawn_) send(announce_packet(i, ttl), nullptr, 0);
}

void MdnsResponder::run() {
    using clock = std::chrono::steady_clock;
    auto next_check = clock::now();
    int announces_left = 0;
    auto next_announce = clock::now();
    auto back_at = clock::now();
    while (run_.load()) {
        auto now = clock::now();
        if (now >= next_check) {          // the address, every 5 s: announce a new one (twice, RFC 6762 8.3)
            next_check = now + std::chrono::seconds(5);
            unsigned ifindex = 0;
            uint32_t a = sl::net::lan_ipv4(&ifindex);
            // a new address, or the same one on another interface (a static address moved from Ethernet to Wi-Fi:
            // the group joined and the multicast interface set again, or the announcements go out of the old one)
            // the same address after the cable was out (the kernel's count of carrier changes moved): announced
            // again, a browser that saw the link go may have dropped us
            if (a && a == addr_ && ifindex == ifindex_) {
                char ifn[IF_NAMESIZE] = "";
                if (if_indextoname(ifindex, ifn)) {
                    const long cc = sl::fs::read_long(std::string("/sys/class/net/") + ifn + "/carrier_changes", -1);
                    if (carrier_changes_ >= 0 && cc >= 0 && cc != carrier_changes_) {
                        LOGI("mdns", "%s's link came and went: announced again", ifn);
                        announces_left = 2;
                        next_announce = now;
                    }
                    carrier_changes_ = cc;
                }
            }
            if (a != addr_ || (a && ifindex != ifindex_)) {
                if (addr_ == 0 || a != 0) {
                    if (addr_ && ifindex_ && ifindex != ifindex_) {   // the old interface's group left
                        ip_mreqn old{};
                        old.imr_multiaddr.s_addr = inet_addr("224.0.0.251");
                        old.imr_address.s_addr = addr_;
                        old.imr_ifindex = static_cast<int>(ifindex_);
                        setsockopt(fd_, IPPROTO_IP, IP_DROP_MEMBERSHIP, &old, sizeof old);
                    }
                    addr_ = a;
                    ifindex_ = ifindex;
                    carrier_changes_ = -1;
                    if (a) {
                        char t[INET_ADDRSTRLEN];
                        in_addr ia{a};
                        {
                            std::lock_guard<std::mutex> l(mu_);
                            for (auto& sv : services_)
                                LOGI("mdns", "\"%s\" %s.local on %s.local (%s)", sv.instance.c_str(),
                                             sv.type.c_str(), host_.c_str(), inet_ntop(AF_INET, &ia, t, sizeof t));
                        }
                        ip_mreqn m{};
                        m.imr_multiaddr.s_addr = inet_addr("224.0.0.251");
                        m.imr_address.s_addr = a;
                        m.imr_ifindex = static_cast<int>(ifindex);
                        setsockopt(fd_, IPPROTO_IP, IP_ADD_MEMBERSHIP, &m, sizeof m);   // on that interface
                        // and send there by interface: for 224.0.0.x with an outgoing interface the kernel takes no
                        // route (with policy routing there may be none for multicast: "Network is unreachable")
                        ip_mreqn mi{};
                        mi.imr_address.s_addr = a;
                        mi.imr_ifindex = static_cast<int>(ifindex);
                        setsockopt(fd_, IPPROTO_IP, IP_MULTICAST_IF, &mi, sizeof mi);
                        announces_left = 2;
                        next_announce = now;
                    }
                } else addr_ = 0;
            }
            // the IPv6 addresses of the same interface: a change (a new prefix, IPv6 turned on or off) announced
            char ifn[IF_NAMESIZE] = "";
            auto v6 = addr_ && if_indextoname(ifindex_, ifn) ? sl::net::ipv6_addrs(ifn) : decltype(addrs6_){};
            if (v6 != addrs6_) {
                addrs6_ = std::move(v6);
                std::string list;
                for (const auto& x : addrs6_) list += " " + sl::net::ipv6_str(x);
                LOGI("mdns", "IPv6:%s", list.empty() ? " none" : list.c_str());
                if (addr_) { announces_left = 2; next_announce = now; }
            }
        }
        if (int c = cycle_req_.exchange(-1); c >= 0 && addr_ && withdrawn_ < 0) {
            bool ok;
            { std::lock_guard<std::mutex> l(mu_); ok = c < static_cast<int>(services_.size()); }
            if (ok) {
                // PTR, SRV and TXT with TTL 0; the host's A stays (the other service still uses it).  The wait is
                // longer than a browser's expiry pass (python-zeroconf keeps a goodbye for 1 s and sweeps its cache
                // every 10 s), so it sees the service removed and then added, not merely refreshed
                send(packet({{K_PTR, c}, {K_SRV, c}, {K_TXT, c}}, {}, 0), nullptr, 0);
                withdrawn_ = c;
                back_at = now + std::chrono::seconds(WITHDRAW_S);
                LOGI("mdns", "service %d withdrawn for %d s", c, WITHDRAW_S);
            }
        }
        if (withdrawn_ >= 0 && now >= back_at) { withdrawn_ = -1; reannounce_.store(true); }
        if (reannounce_.exchange(false) && addr_) { announces_left = 2; next_announce = now; }
        if (announces_left > 0 && now >= next_announce) {
            announce(TTL);
            announces_left--;
            next_announce = now + std::chrono::seconds(1);
        }
        // asleep until the next timer (the address check, an announcement, a withdrawal's end) or a request (wake_)
        auto due = next_check;
        if (announces_left > 0 && next_announce < due) due = next_announce;
        if (withdrawn_ >= 0 && back_at < due) due = back_at;
        long ms = std::chrono::duration_cast<std::chrono::milliseconds>(due - clock::now()).count();
        pollfd p[2] = {{fd_, POLLIN, 0}, {wake_.fd(), POLLIN, 0}};
        int r = poll(p, 2, static_cast<int>(ms < 0 ? 0 : ms > 5000 ? 5000 : ms > 250 && wake_.fd() < 0 ? 250 : ms));
        if (r > 0 && (p[1].revents & POLLIN)) wake_.drain();
        if (r <= 0 || !(p[0].revents & POLLIN)) continue;
        uint8_t buf[1500];
        sockaddr_in from{};
        socklen_t flen = sizeof from;
        ssize_t n = recvfrom(fd_, buf, sizeof buf, 0, reinterpret_cast<sockaddr*>(&from), &flen);
        if (n < 12 || !addr_) continue;
        bool unicast = false;
        auto pkt = reply(buf, static_cast<size_t>(n), ntohs(from.sin_port) == 5353, &unicast);
        if (pkt.empty()) continue;
        if (unicast) send(pkt, &from, flen);
        else send(pkt, nullptr, 0);
    }
    announce(0);   // goodbye
}

std::vector<uint8_t> MdnsResponder::reply(const uint8_t* buf, size_t n, bool from_mdns_port, bool* unicast_out) {
    if (n < 12) return {};
    const std::string host = sl::lower(host_) + ".local";
    uint16_t flags = static_cast<uint16_t>(buf[2] << 8 | buf[3]), qd = static_cast<uint16_t>(buf[4] << 8 | buf[5]);
    std::lock_guard<std::mutex> l(mu_);
    if (flags & 0x8000) {                         // a response, not a query: only looked at for our names
        check_conflict(buf, n, host);
        return {};
    }
    std::vector<Rec> answers, extra;
    auto want = [](std::vector<Rec>& v, Rec r) { for (auto& x : v) if (x == r) return; v.push_back(r); };
    bool unicast = !from_mdns_port;               // a one-shot resolver: answer it directly, its id echoed
    size_t off = 12, q_end = 12;
    uint16_t parsed = 0;                          // questions read whole (a legacy reply repeats those)
    for (unsigned q = 0; q < qd && q < 32; q++) {
        std::string name;
        if (!read_name(buf, n, off, name) || off + 4 > n) break;
        uint16_t type = static_cast<uint16_t>(buf[off] << 8 | buf[off + 1]);
        uint16_t qclass = static_cast<uint16_t>(buf[off + 2] << 8 | buf[off + 3]);
        off += 4;
        q_end = off;
        parsed++;
        if (qclass & 0x8000) unicast = true;      // QU
        bool any = type == T_ANY;
        if (name == host && (type == T_A || any)) want(answers, {K_A, -1});
        if (name == host && (type == T_AAAA || any)) {
            for (int i = 0; i < static_cast<int>(addrs6_.size()); i++) want(answers, {K_AAAA, i});
            if (addrs6_.empty() && !any) want(answers, {K_NSEC, -1});   // none: said at once, no wait for it
        }
        for (int i = 0; i < static_cast<int>(services_.size()); i++) {
            if (i == withdrawn_) continue;
            std::string st = sl::lower(services_[i].type) + ".local", inst = sl::lower(inst_label(services_[i].instance)) + "." + st;
            if (name == st && (type == T_PTR || any)) want(answers, {K_PTR, i});
            else if (name == ENUM && (type == T_PTR || any)) want(answers, {K_ENUM, i});
            if (name == inst && (type == T_SRV || any)) want(answers, {K_SRV, i});
            if (name == inst && (type == T_TXT || any)) want(answers, {K_TXT, i});
        }
    }
    if (answers.empty()) return {};
    for (auto& r : std::vector<Rec>(answers)) {
        std::vector<Rec> host_rr;
        host_recs(host_rr);
        if (r.kind == K_PTR) { want(extra, {K_SRV, r.svc}); want(extra, {K_TXT, r.svc}); for (auto& h : host_rr) want(extra, h); }
        if (r.kind == K_SRV) for (auto& h : host_rr) want(extra, h);
        if (r.kind == K_A || r.kind == K_AAAA) { for (auto& h : host_rr) want(extra, h); want(extra, {K_NSEC, -1}); }
    }
    std::vector<Rec> add;
    for (auto& r : extra) { bool dup = false; for (auto& a : answers) dup |= a == r; if (!dup) add.push_back(r); }
    uint16_t id = unicast ? static_cast<uint16_t>(buf[0] << 8 | buf[1]) : 0;
    if (unicast_out) *unicast_out = unicast;
    // a legacy resolver (not from port 5353) gets its question back, and a short TTL (RFC 6762 6.7).  The question is
    // copied as it came, at the same offset, so its name pointers hold as long as they point before its end (a pointer
    // further on would land in our records: such a query is not answered)
    if (!from_mdns_port) {
        for (size_t at = 12, q = 0; q < parsed; q++) {
            while (at < q_end && buf[at] && (buf[at] & 0xc0) != 0xc0) at += 1u + buf[at];
            if (at >= q_end) return {};
            if (buf[at]) {   // a pointer ends the name
                if (at + 1 >= q_end || static_cast<size_t>((buf[at] & 0x3f) << 8 | buf[at + 1]) >= at) return {};
                at += 2;
            } else {
                at += 1;
            }
            at += 4;   // type, class
        }
        return packet(answers, add, 10, id, std::vector<uint8_t>(buf + 12, buf + q_end), parsed);
    }
    return packet(answers, add, TTL, id);
}

// Another device's answer claiming our names: our host name with another address, or one of our service instances
// on another host (two Links named alike).  No probing and no renaming (mdns_responder.h): it is noted, for the
// page and the log, and the owner renames one of them
void MdnsResponder::check_conflict(const uint8_t* buf, size_t n, const std::string& host) {
    if (!addr_) return;
    uint16_t qd = static_cast<uint16_t>(buf[4] << 8 | buf[5]);
    unsigned rrs = static_cast<unsigned>(buf[6] << 8 | buf[7]) + static_cast<unsigned>(buf[10] << 8 | buf[11]);
    size_t off = 12;
    std::string name;
    for (unsigned q = 0; q < qd && q < 32; q++) {
        if (!read_name(buf, n, off, name) || off + 4 > n) return;
        off += 4;
    }
    for (unsigned r = 0; r < rrs && r < 64; r++) {
        if (!read_name(buf, n, off, name) || off + 10 > n) return;
        const uint16_t type = static_cast<uint16_t>(buf[off] << 8 | buf[off + 1]);
        const uint32_t ttl = static_cast<uint32_t>(buf[off + 4]) << 24 | static_cast<uint32_t>(buf[off + 5]) << 16 |
                             static_cast<uint32_t>(buf[off + 6]) << 8 | buf[off + 7];
        const uint16_t len = static_cast<uint16_t>(buf[off + 8] << 8 | buf[off + 9]);
        off += 10;
        if (off + len > n) return;
        const size_t rdata = off;
        off += len;
        if (!ttl) continue;                       // a goodbye
        std::string what;
        if (type == T_A && len == 4 && name == host) {
            uint32_t a;
            std::memcpy(&a, buf + rdata, 4);
            if (a == addr_) continue;
            char ip[INET_ADDRSTRLEN] = "?";
            inet_ntop(AF_INET, &a, ip, sizeof ip);
            what = host + " is also used by " + ip;
        } else if (type == T_SRV && len > 6) {
            for (const auto& s : services_) {
                if (name != sl::lower(inst_label(s.instance)) + "." + sl::lower(s.type) + ".local") continue;
                size_t t = rdata + 6;
                std::string target;
                if (read_name(buf, n, t, target) && target != host)
                    what = "\"" + inst_label(s.instance) + "\" (" + s.type + ") is also announced by " + target;
            }
        }
        if (what.empty()) continue;
        std::lock_guard<std::mutex> c(conflict_mu_);
        if (what != conflict_) LOGW("mdns", "name conflict: %s", what.c_str());
        conflict_ = what;
        conflict_ms_ = sl::mono_ms();
    }
}

std::string MdnsResponder::conflict() const {
    std::lock_guard<std::mutex> c(conflict_mu_);
    // forgotten 10 minutes after it was last seen (the other device renamed, or gone)
    return conflict_ms_ && sl::mono_ms() - conflict_ms_ < 600000 ? conflict_ : "";
}
