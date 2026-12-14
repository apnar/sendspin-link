// The mDNS responder (src/mdns_responder.cpp) as a filter, for tests/mdns_interop_test.py: each input line
// "<from port 5353: 0 or 1> <query in hex>" gets "<unicast: 0 or 1> <reply in hex>" (an empty reply: "- -").
// The service is the Link's: "Echo Link" on echo-link.local, port 8928, at 127.0.0.1; with an argument, also at
// that IPv6 address (32 hex digits)
#include <array>
#include <cstdio>
#include <iostream>
#include <string>
#include <vector>

#include "mdns_responder.h"

int main(int argc, char** argv) {
    MdnsResponder m("Echo Link", "echo-link", 8928, "/sendspin");
    m.set_address_for_test(0x0100007f);
    if (argc > 1 && std::string(argv[1]).size() == 32) {
        std::array<uint8_t, 16> a{};
        for (size_t i = 0; i < 16; i++) a[i] = static_cast<uint8_t>(std::stoi(std::string(argv[1]).substr(2 * i, 2), nullptr, 16));
        m.set_address6_for_test({a});
    }
    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.size() < 3) continue;
        const bool mdns_port = line[0] == '1';
        std::vector<uint8_t> q;
        for (size_t i = 2; i + 1 < line.size(); i += 2) q.push_back(static_cast<uint8_t>(std::stoi(line.substr(i, 2), nullptr, 16)));
        bool uni = false;
        const std::vector<uint8_t> r = m.reply(q.data(), q.size(), mdns_port, &uni);
        if (r.empty()) {
            std::printf("- -\n");
        } else {
            std::printf("%d ", uni ? 1 : 0);
            for (uint8_t b : r) std::printf("%02x", b);
            std::printf("\n");
        }
        std::fflush(stdout);
    }
    return 0;
}
