// Improv's rules and the GATT server's limits with a stand-in radio: what a phone (or somebody else's) can and cannot
// make the Link do.  Built with the fuzzers (fuzz/CMakeLists.txt, sanitizers on); runs in about a minute:
//   build-fuzz/fuzz/improv_test
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

#include "improv.h"

namespace {

int failures = 0;
#define CHECK(c)                                                                  \
    do {                                                                          \
        if (!(c)) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } \
        else std::printf("ok   %s\n", #c);                                        \
    } while (0)

int64_t now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

struct Fake : BleIface {
    std::atomic<int> notified[8] = {}, drops{0}, ups{0};
    std::atomic<int64_t> result_at{0}, drop_at{0};
    bool up() override { ups++; return true; }
    void down() override {}
    bool advertise(const std::string&, const std::string&) override { return true; }
    void notify(int c) override {
        if (c >= 0 && c < 8) notified[c]++;
        if (c == 3) result_at = now_ms();   // the result (improv.cpp: C_RESULT)
    }
    void drop() override { drops++; drop_at = now_ms(); }
};

// GATT handles (gatt_server.cpp: GAP 1-5, the service at 6): state 8 (CCCD 9), error 11 (12), RPC 14, result 16 (17)
constexpr uint16_t H_STATE = 8, H_ERROR = 11, H_RPC = 14, H_RESULT = 16, CCCD_ERROR = 12;

std::string pdu(std::initializer_list<int> b) { std::string s; for (int v : b) s.push_back(static_cast<char>(v)); return s; }
std::string req(GattServer& g, const std::string& p) {
    std::string rsp;
    g.handle(reinterpret_cast<const uint8_t*>(p.data()), p.size(), &rsp);
    return rsp;
}
std::string write_req(uint16_t h, const std::string& v) {
    return pdu({0x12, h & 0xff, h >> 8}) + v;
}
std::string read_req(uint16_t h) { return pdu({0x0a, h & 0xff, h >> 8}); }
// An Improv packet: command, length, strings, checksum
std::string packet(int cmd, const std::vector<std::string>& strings) {
    std::string d;
    for (const auto& s : strings) { d.push_back(static_cast<char>(s.size())); d += s; }
    std::string p = pdu({cmd, static_cast<int>(d.size())}) + d;
    unsigned sum = 0;
    for (char c : p) sum += static_cast<uint8_t>(c);
    p.push_back(static_cast<char>(sum));
    return p;
}
// Waits return as soon as the condition holds: generous limits cost a fast machine nothing, and a loaded one (CI's
// two cores, the sanitizers) needs them
void wait_for(const std::function<bool()>& f, int secs) {
    for (int i = 0; i < secs * 30 && !f(); i++) std::this_thread::sleep_for(std::chrono::milliseconds(100));
}
// A switch asked (the join hook has been called): until Improv has finished it.  The state leaves "provisioning"
// only once the worker has the result, and reading it takes Improv's lock, which the worker holds until it has let
// go of the command: the next one is then not refused as "busy"
void settled(GattServer& g) {
    wait_for([&] { return req(g, read_req(H_STATE)) != pdu({0x0b, 0x03}); }, 5);
}

}  // namespace

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);   // in order with Improv's own lines (stderr)
    std::atomic<bool> online{false}, set_up{false};
    std::atomic<int> joins{0}, scans{0};
    std::atomic<bool> slow_ok{false};   // the next join takes 4 s (longer than "online" below) and works
    ImprovHooks h;
    h.enabled = [] { return true; };
    h.online = [&] { return online.load(); };
    h.set_up = [&] { return set_up.load(); };
    h.name = "Echo Link";
    h.version = "test";
    h.scan = [&](std::vector<WifiNet>* n) { scans++; n->push_back({"home", -50, true}); return true; };
    h.join = [&](const std::string&, const std::string&, std::string* url, std::string* why) {
        joins++;
        if (slow_ok.exchange(false)) {
            std::this_thread::sleep_for(std::chrono::seconds(4));
            *url = "http://192.0.2.10/";
            return true;
        }
        *why = "test";
        return false;
    };
    Improv im(h);
    Fake ble;
    // oobe 1, lost 1, auth 60, provisioned 60, online 3, wait 5, ident 60, link 4, held 6
    im.set_times("1 1 60 60 3 5 60 4 6");
    im.start(&ble);
    GattServer& g = im.gatt();

    std::printf("-- the GATT server's limits\n");
    {
        std::string last;
        for (int i = 0; i < 100; i++) last = req(g, pdu({0x16, H_RPC, 0, 0, 0}));   // empty prepared writes
        CHECK(last.size() == 5 && static_cast<uint8_t>(last[0]) == 0x01 && last[4] == 0x09);   // "prepare queue full"
        req(g, pdu({0x18, 0x00}));                                                          // cancelled
        req(g, write_req(CCCD_ERROR, pdu({0x02, 0x00})));                                   // indications only
        CHECK(g.notification(1).empty());
        req(g, write_req(CCCD_ERROR, pdu({0x01, 0x00})));
        CHECK(!g.notification(1).empty());
        g.reset();
        req(g, pdu({0x02, 0x05, 0x02}));   // MTU 517, as phones ask (a join's packet does not fit in 23)
    }

    std::printf("-- not set up, no network: open to any phone\n");
    wait_for([&] { return im.ring() == 1; }, 5);
    CHECK(im.ring() == 1);
    im.on_connection(true);
    req(g, write_req(H_RPC, packet(4, {})));                                              // a scan, no press needed
    wait_for([&] { return scans.load() == 1; }, 5);
    wait_for([&] { return req(g, read_req(H_RESULT)).size() > 4; }, 5);
    CHECK(scans.load() == 1);
    CHECK(req(g, read_req(H_RESULT)).size() > 4);
    std::printf("-- an error told again each time\n");
    {
        const int before = ble.notified[1].load();
        req(g, write_req(H_RPC, pdu({0x01, 0x00, 0x00})));                                 // bad checksum
        req(g, write_req(H_RPC, pdu({0x01, 0x00, 0x00})));
        CHECK(ble.notified[1].load() - before == 2);
        CHECK(req(g, read_req(H_ERROR)) == pdu({0x0b, 0x01}));
    }
    std::printf("-- a stray piece does not swallow the next packet\n");
    req(g, write_req(H_RPC, pdu({0x01, 0xff})));
    std::this_thread::sleep_for(std::chrono::milliseconds(2200));
    req(g, write_req(H_RPC, packet(2, {})));                                              // identify
    bool identified = false;
    wait_for([&] { return identified = identified || im.take_identify(); }, 3);
    CHECK(identified);
    std::printf("-- the next phone does not read the last one's result\n");
    im.on_connection(false);
    im.on_connection(true);
    CHECK(req(g, read_req(H_RESULT)) == pdu({0x0b}));

    std::printf("-- failed switches on a network do not keep the radio on\n");
    online.store(true);
    const int drops0 = ble.drops.load();
    auto t0 = std::chrono::steady_clock::now();
    while (ble.drops.load() == drops0 && std::chrono::steady_clock::now() - t0 < std::chrono::seconds(15)) {
        req(g, write_req(H_RPC, packet(1, {"elsewhere", "password1"})));
        std::this_thread::sleep_for(std::chrono::milliseconds(700));
    }
    const double held = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("     let go after %.1f s, %d joins tried\n", held, joins.load());
    CHECK(ble.drops.load() > drops0);
    CHECK(held < 10);
    im.on_connection(false);
    wait_for([&] { return im.ring() == 0; }, 5);
    CHECK(im.ring() == 0);

    std::printf("-- set up: a phone that keeps talking is still let go, and needs the button\n");
    set_up.store(true);
    online.store(false);
    // advertising as set up (a phone needs the button), not still as not set up: a phone connecting before Improv saw
    // the change is let go as one to "a Link set up meanwhile" (slow under ThreadSanitizer)
    wait_for([&] { return im.ring() == 1 && im.status().find("action button") != std::string::npos; }, 10);
    CHECK(im.ring() == 1);
    im.on_connection(true);
    wait_for([&] { return im.ring() == 2; }, 3);
    CHECK(im.ring() == 2);                                                                // waits for the button
    CHECK(req(g, read_req(H_STATE)) == pdu({0x0b, 0x01}));                                 // authorization required
    req(g, write_req(H_RPC, packet(4, {})));                                              // not authorized
    wait_for([&] { return req(g, read_req(H_ERROR)) == pdu({0x0b, 0x04}); }, 5);
    CHECK(req(g, read_req(H_RESULT)) == pdu({0x0b}) + packet(4, {}));                      // an empty list
    CHECK(req(g, read_req(H_ERROR)) == pdu({0x0b, 0x04}));                                 // "not authorized"
    const int drops1 = ble.drops.load();
    t0 = std::chrono::steady_clock::now();
    while (ble.drops.load() == drops1 && std::chrono::steady_clock::now() - t0 < std::chrono::seconds(15)) {
        im.on_heard();
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
    }
    const double linked = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("     let go after %.1f s\n", linked);
    CHECK(ble.drops.load() > drops1 && linked < 7);
    im.on_connection(false);
    std::printf("-- the press, for a phone that waits\n");
    CHECK(!im.authorize());                                                               // nobody waits: the music's
    im.on_connection(true);
    wait_for([&] { return im.ring() == 2; }, 3);
    CHECK(im.authorize());
    wait_for([&] { return req(g, read_req(H_STATE)) == pdu({0x0b, 0x02}); }, 3);
    CHECK(req(g, read_req(H_STATE)) == pdu({0x0b, 0x02}));                                 // authorized (H_STATE right)
    const int scans0 = scans.load();
    const std::string no_list = pdu({0x0b}) + packet(4, {});
    req(g, write_req(H_RPC, packet(4, {})));
    wait_for([&] { return scans.load() > scans0; }, 5);
    CHECK(scans.load() > scans0);
    // until the list is answered (the command let go of): a switch sent while the scan runs is refused as busy
    wait_for([&] { return req(g, read_req(H_RESULT)).size() > no_list.size(); }, 5);
    const int joins0 = joins.load();                                                      // (before the write)
    req(g, write_req(H_RPC, packet(1, {"elsewhere", "password1"})));                       // fails: the press still holds
    wait_for([&] { return joins.load() > joins0; }, 5);
    settled(g);
    CHECK(req(g, read_req(H_ERROR)) == pdu({0x0b, 0x03}));                                 // unable to connect
    req(g, write_req(H_RPC, packet(1, {"elsewhere", "password2"})));
    wait_for([&] { return joins.load() > joins0 + 1; }, 5);
    settled(g);
    CHECK(joins.load() == joins0 + 2);                                                    // a second try, no second press
    std::printf("-- a press is good for three failed switches, not more\n");
    req(g, write_req(H_RPC, packet(1, {"elsewhere", "password3"})));
    wait_for([&] { return joins.load() > joins0 + 2; }, 5);
    settled(g);
    CHECK(joins.load() == joins0 + 3);
    req(g, write_req(H_RPC, packet(1, {"elsewhere", "password4"})));
    wait_for([&] { return req(g, read_req(H_ERROR)) == pdu({0x0b, 0x04}); }, 5);
    std::this_thread::sleep_for(std::chrono::milliseconds(300));   // (and no join comes after all)
    CHECK(joins.load() == joins0 + 3);
    CHECK(req(g, read_req(H_ERROR)) == pdu({0x0b, 0x04}));                                 // "not authorized"
    im.on_connection(false);

    std::printf("-- a slow switch while the old network is back: the phone hears the result before it is let go\n");
    im.on_connection(true);
    wait_for([&] { return im.ring() == 2; }, 3);
    CHECK(im.authorize());
    online.store(true);
    slow_ok.store(true);
    ble.result_at = 0;
    const int drops2 = ble.drops.load();
    req(g, write_req(H_RPC, packet(1, {"newnet", "password5"})));
    wait_for([&] { return ble.result_at.load() != 0; }, 8);
    wait_for([&] { return ble.drops.load() > drops2; }, 8);
    std::printf("     let go %lld ms after the result\n", static_cast<long long>(ble.drop_at.load() - ble.result_at.load()));
    CHECK(ble.result_at.load() != 0);
    CHECK(ble.drops.load() > drops2 && ble.drop_at.load() - ble.result_at.load() >= 1500);
    im.on_connection(false);

    im.stop();
    std::printf("%s (%d failed)\n", failures ? "FAILED" : "all passed", failures);
    return failures ? 1 : 0;
}
