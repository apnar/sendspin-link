// The ESPHome native API (esphome_api.cpp): one raw connection per input, plaintext framing or Noise.  The first
// byte picks whether the device already has a key (then only the Noise handshake is reachable, and the fuzzer meets
// the MAC); without one every message handler is reachable in plaintext, as Home Assistant's adoption needs.
#include "esphome_api.h"
#include "fuzz_util.h"

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <unistd.h>

static std::string key_path() {
    static std::string p = [] {
        char t[] = "/tmp/sl-fuzz-esphome-XXXXXX";
        const char* d = mkdtemp(t);
        return std::string(d ? d : "/tmp") + "/esphome-key";
    }();
    return p;
}

static EsphomeApi::Handlers handlers() {
    using E = EsphomeApi;
    E::Handlers h;
    h.device = [] { return E::Device{"echo-link-fuzz", "Echo Link", "AA:BB:CC:DD:EE:FF", "0", "Echo Link", 80}; };
    h.entities = [] {
        auto p = std::make_shared<std::vector<E::Entity>>();
        auto& v = *p;
        E::Entity e{};
        e.kind = E::Kind::SWITCH; e.key = 1; e.object_id = "line_in"; e.name = "Line in"; v.push_back(e);
        e = {}; e.kind = E::Kind::NUMBER; e.key = 2; e.object_id = "max_volume"; e.name = "Max"; e.min = 0; e.max = 100; v.push_back(e);
        e = {}; e.kind = E::Kind::SELECT; e.key = 3; e.object_id = "input"; e.name = "Input"; e.options = {"auto", "rca"}; v.push_back(e);
        e = {}; e.kind = E::Kind::BUTTON; e.key = 4; e.object_id = "restart"; e.name = "Restart"; v.push_back(e);
        e = {}; e.kind = E::Kind::SENSOR; e.key = 5; e.object_id = "level"; e.name = "Level"; e.unit = "dB"; v.push_back(e);
        e = {}; e.kind = E::Kind::TEXT_SENSOR; e.key = 6; e.object_id = "conn"; e.name = "Conn"; v.push_back(e);
        e = {}; e.kind = E::Kind::BINARY_SENSOR; e.key = 7; e.object_id = "signal"; e.name = "Signal"; v.push_back(e);
        return std::shared_ptr<const std::vector<E::Entity>>(p);
    };
    h.state = [](uint32_t k) { E::State s; s.b = k & 1; s.f = static_cast<float>(k); s.s = "auto"; return s; };
    h.command = [](uint32_t, const E::State&) {};
    h.sendspin_client_id = [] { return std::string("client-id"); };
    h.pairing_token = [] { return std::string("token"); };
    h.want_time = [] { return true; };
    h.time = [](uint32_t, const std::string&) {};
    return h;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    if (size < 1) return 0;
    const std::string kp = key_path();
    ::unlink(kp.c_str());
    if (data[0] & 1) {
        if (FILE* f = std::fopen(kp.c_str(), "w")) { std::fputs("AAECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHh8=\n", f); std::fclose(f); }
    }
    EsphomeApi api(0, kp, handlers());
    over_socketpair(data + 1, size - 1, [&](int fd) { api.serve_fd(fd); }, true);
    return 0;
}
