// The mDNS responder's answers (src/mdns_responder.cpp reply()) to crafted queries: no socket, nothing announced
#include <cstdio>
#include <string>
#include <vector>

#include "mdns_responder.h"

static int failed = 0;
#define CHECK(c, ...) do { if (!(c)) { std::printf("FAIL %s:%d: ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); failed++; } } while (0)

namespace {

std::vector<uint8_t> query(const std::string& name, uint16_t type, bool qu = false, uint16_t id = 0x1234) {
    std::vector<uint8_t> b = {static_cast<uint8_t>(id >> 8), static_cast<uint8_t>(id), 0, 0, 0, 1, 0, 0, 0, 0, 0, 0};
    size_t at = 0;
    while (at <= name.size()) {
        size_t dot = name.find('.', at);
        if (dot == std::string::npos) dot = name.size();
        b.push_back(static_cast<uint8_t>(dot - at));
        b.insert(b.end(), name.begin() + static_cast<long>(at), name.begin() + static_cast<long>(dot));
        at = dot + 1;
    }
    b.push_back(0);
    b.push_back(static_cast<uint8_t>(type >> 8));
    b.push_back(static_cast<uint8_t>(type));
    b.push_back(qu ? 0x80 : 0);
    b.push_back(1);
    return b;
}

bool skip_name(const std::vector<uint8_t>& p, size_t& off) {
    while (off < p.size()) {
        uint8_t l = p[off];
        if ((l & 0xc0) == 0xc0) { off += 2; return off <= p.size(); }
        off += 1u + l;
        if (l == 0) return true;
    }
    return false;
}

struct Answer { uint16_t id = 0, qd = 0; std::vector<uint16_t> types, classes; bool ok = false; };

Answer parse(const std::vector<uint8_t>& p) {
    Answer a;
    if (p.size() < 12) return a;
    a.id = static_cast<uint16_t>(p[0] << 8 | p[1]);
    a.qd = static_cast<uint16_t>(p[4] << 8 | p[5]);
    unsigned rr = static_cast<unsigned>(p[6] << 8 | p[7]) + static_cast<unsigned>(p[10] << 8 | p[11]);
    size_t off = 12;
    for (unsigned i = 0; i < a.qd; i++) { if (!skip_name(p, off)) return a; off += 4; }
    for (unsigned i = 0; i < rr; i++) {
        if (!skip_name(p, off) || off + 10 > p.size()) return a;
        a.types.push_back(static_cast<uint16_t>(p[off] << 8 | p[off + 1]));
        a.classes.push_back(static_cast<uint16_t>(p[off + 2] << 8 | p[off + 3]));
        off += 10u + static_cast<unsigned>(p[off + 8] << 8 | p[off + 9]);
    }
    a.ok = off == p.size();
    return a;
}

bool has(const Answer& a, uint16_t t) { for (auto x : a.types) if (x == t) return true; return false; }
bool any_flush(const Answer& a) { for (auto c : a.classes) if (c & 0x8000) return true; return false; }

}  // namespace

int main() {
    MdnsResponder m("Echo Link", "echo-link", 8928, "/sendspin");
    m.set_address_for_test(0x0100007f);
    bool uni = false;
    const std::string inst = "Echo Link._sendspin._tcp.local";

    auto q = query("echo-link.local", 1);
    Answer a = parse(m.reply(q.data(), q.size(), true, &uni));
    CHECK(a.ok && has(a, 1) && a.qd == 0 && a.id == 0 && !uni, "A from port 5353: multicast, no question, id 0");
    CHECK(has(a, 47), "A: an NSEC beside it (no AAAA)");

    q = query("echo-link.local", 28);
    a = parse(m.reply(q.data(), q.size(), true, &uni));
    CHECK(a.ok && has(a, 47) && !has(a, 28), "AAAA: answered with an NSEC");

    q = query(inst, 255);
    a = parse(m.reply(q.data(), q.size(), true, &uni));
    CHECK(a.ok && has(a, 33) && has(a, 16), "ANY for the instance: SRV and TXT");

    q = query("_sendspin._tcp.local", 12);
    a = parse(m.reply(q.data(), q.size(), true, &uni));
    CHECK(a.ok && has(a, 12) && has(a, 33) && has(a, 16) && has(a, 1), "PTR: with SRV, TXT and A");

    q = query("_sendspin._tcp.local", 12, true);
    a = parse(m.reply(q.data(), q.size(), true, &uni));
    CHECK(a.ok && uni && a.qd == 0, "QU from port 5353: unicast, no question");

    q = query("echo-link.local", 1, false, 0xbeef);
    a = parse(m.reply(q.data(), q.size(), false, &uni));
    CHECK(a.ok && uni && a.id == 0xbeef && a.qd == 1 && has(a, 1), "legacy resolver: unicast, its id and its question back");
    CHECK(!any_flush(a) && !a.classes.empty(), "legacy resolver: no cache-flush bit (class IN)");
    q = query("echo-link.local", 1);
    a = parse(m.reply(q.data(), q.size(), true, &uni));
    CHECK(any_flush(a), "from port 5353: the cache-flush bit on the A record");
    // a legacy query whose question points forward (into what would be our records): not answered
    q = query("echo-link.local", 1, false, 0xbeef);
    q.resize(12);
    q.insert(q.end(), {0xc0, 0x40, 0, 1, 0, 1});
    CHECK(m.reply(q.data(), q.size(), false, &uni).empty(), "legacy question with a forward pointer: no answer");

    q = query("other.local", 1);
    CHECK(m.reply(q.data(), q.size(), true, &uni).empty(), "someone else's name: no answer");

    // announcements: the A and the NSEC without IPv6 (a cache drops an old AAAA at once); with IPv6 every AAAA and
    // no NSEC; well under 1500 bytes with four of them
    a = parse(m.announce_packet(0, 120));
    CHECK(a.ok && has(a, 12) && has(a, 33) && has(a, 1) && has(a, 47) && !has(a, 28), "announce, no IPv6: A and NSEC");
    std::array<uint8_t, 16> v6{};
    v6[0] = 0x20; v6[1] = 0x01; v6[2] = 0x0d; v6[3] = 0xb8;
    std::vector<std::array<uint8_t, 16>> four;
    for (uint8_t k = 1; k <= 4; k++) { v6[15] = k; four.push_back(v6); }
    m.set_address6_for_test(four);
    const auto p4 = m.announce_packet(0, 120);
    a = parse(p4);
    int aaaa = 0;
    for (auto t : a.types) aaaa += t == 28;
    CHECK(a.ok && aaaa == 4 && !has(a, 47) && p4.size() < 1500, "announce, four IPv6: four AAAA, no NSEC, %zu bytes", p4.size());

    if (failed) std::printf("%d failed\n", failed);
    else std::printf("mdns_test: all passed\n");
    return failed ? 1 : 0;
}
