// The settings forms (settings.cpp): any form a browser on the LAN can send (with no password set, anyone can).
// Input: KEY=VALUE pairs split on '&' and the first '=', raw bytes (no URL decoding, so every byte reaches the
// validators).  The first byte picks the daemon's settings or the network's.  Checked after every accepted form:
//   - the file written reads back to the same settings (no value can add, drop or change another key);
//   - nothing written to network.conf, which link-net and the run script source as shell, can be shell syntax.
#include "settings.h"

#include <cstdlib>
#include <string>
#include <unistd.h>

static std::string dir() {
    static std::string d = [] {
        char t[] = "/tmp/sl-fuzz-settings-XXXXXX";
        const char* p = mkdtemp(t);
        return std::string(p ? p : "/tmp");
    }();
    return d;
}

static std::map<std::string, std::string> form(const uint8_t* d, size_t n) {
    std::map<std::string, std::string> kv;
    std::string s(reinterpret_cast<const char*>(d), n);
    size_t i = 0;
    while (i <= s.size()) {
        size_t amp = s.find('&', i);
        if (amp == std::string::npos) amp = s.size();
        std::string pair = s.substr(i, amp - i);
        size_t eq = pair.find('=');
        if (eq != std::string::npos) kv[pair.substr(0, eq)] = pair.substr(eq + 1);
        i = amp + 1;
    }
    return kv;
}

static bool shell_safe(const std::string& v) {
    for (unsigned char c : v) {
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                  c == '.' || c == '-' || c == '_' || c == ':' || c == '/' || c == ' ' || c == ',';
        if (!ok) return false;
    }
    return true;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    if (size < 1) return 0;
    auto kv = form(data + 1, size - 1);
    std::string err;
    if (data[0] & 1) {
        NetworkSettings n;
        // a saved network to fall back on (the password-less path for the same name)
        n.wifi_ssid = "home"; n.wifi_psk = std::string(64, 'a');
        if (!network_apply(n, kv, &err)) return 0;
        auto pairs = network_pairs(n);
        for (auto& [k, v] : pairs) if (!shell_safe(k) || !shell_safe(v)) std::abort();
        const std::string p = dir() + "/network.conf";
        if (!conf_write(p, pairs, "fuzz", 0600)) return 0;
        NetworkSettings back;
        network_load(back, p);
        if (network_pairs(back) != pairs) std::abort();
    } else {
        Settings s;
        settings_apply(s, kv, &err);
        const std::string p = dir() + "/settings.conf";
        if (!settings_save(s, p)) return 0;
        Settings back;
        if (!settings_load(back, p)) std::abort();
        if (settings_pairs(back) != settings_pairs(s)) std::abort();
    }
    return 0;
}
