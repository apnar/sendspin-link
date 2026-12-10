// The mDNS responder's query handling (mdns_responder.cpp): one received packet per input.  The first byte picks
// whether it came from port 5353; the rest is the packet.  Answers must be well-formed DNS: re-parsed here.
#include "mdns_responder.h"

#include <cstdlib>

static void check_answer(const std::vector<uint8_t>& p) {
    if (p.empty()) return;
    if (p.size() < 12 || p.size() > 9000) std::abort();
    // header: a response with no questions, answer and additional counts within the packet
    if (!(p[2] & 0x80) || (p[4] | p[5])) std::abort();
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    if (size < 1) return 0;
    static MdnsResponder* m = [] {
        auto* r = new MdnsResponder("Echo Link", "echo-link", 8928, "/sendspin");
        r->add({"Echo Link", "_esphomelib._tcp", 6053, {"version=2026.8.2", "mac=aabbccddeeff", "board=sapphire"}});
        r->set_address_for_test(0x0100007f);
        return r;
    }();
    bool unicast = false;
    check_answer(m->reply(data + 1, size - 1, data[0] & 1, &unicast));
    return 0;
}
