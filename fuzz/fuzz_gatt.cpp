// The GATT server and Improv's packets, as a phone in Bluetooth range sends them: the input is a run of PDUs, each
// a length and its bytes (one byte below 0x80; with its top bit set, its low 7 bits and the next byte: PDUs up to
// the 517-byte MTU and past it), through the Improv service's GattServer (its reads and writes reach Improv), then
// notifications of every characteristic; and the whole input as an Improv packet's strings
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "improv.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    static Improv* improv = [] {
        ImprovHooks h;
        h.enabled = [] { return true; };
        h.online = [] { return false; };
        h.set_up = [] { return false; };
        h.name = "Echo Link";
        h.version = "fuzz";
        return new Improv(h);
    }();
    GattServer& g = improv->gatt();
    g.reset();
    std::string rsp;
    size_t i = 0;
    while (i < size) {
        size_t n = data[i++];
        if ((n & 0x80) && i < size) n = (n & 0x7f) << 8 | data[i++];
        if (n > size - i) n = size - i;
        g.handle(data + i, n, &rsp);
        if (rsp.size() > g.mtu()) __builtin_trap();   // a response never exceeds the MTU
        i += n;
    }
    for (int c = -1; c < 6; c++) {
        std::string n = g.notification(c);
        if (n.size() > g.mtu() || (!n.empty() && n[0] != 0x1b)) __builtin_trap();   // a Handle Value Notification
    }
    std::vector<std::string> s;
    Improv::parse_strings(std::string(reinterpret_cast<const char*>(data), size), &s, 8);
    return 0;
}
