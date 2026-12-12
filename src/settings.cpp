// sendspin-link: settings files (settings.h)
#include "settings.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) a++;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) b--;
    return s.substr(a, b - a);
}

bool parse_int(const std::string& v, int lo, int hi, int* out) {
    if (v.empty() || v.size() > 6) return false;
    char* end = nullptr;
    long x = std::strtol(v.c_str(), &end, 10);
    // the whole string, and at least a digit: strtol stops at an embedded NUL (from a form) as at the end
    if (end == v.c_str() || end != v.c_str() + v.size() || x < lo || x > hi) return false;
    *out = static_cast<int>(x);
    return true;
}

// Decimal digits only (no sign or space, which strtol would take): address parts and the prefix
bool digits(const std::string& v) {
    if (v.empty()) return false;
    for (unsigned char c : v) if (c < '0' || c > '9') return false;
    return true;
}

bool parse_bool(const std::string& v, bool* out) {
    if (v == "on" || v == "true" || v == "1" || v == "yes") { *out = true; return true; }
    if (v == "off" || v == "false" || v == "0" || v == "no") { *out = false; return true; }
    return false;
}

bool one_of(const std::string& v, std::initializer_list<const char*> opts) {
    for (const char* o : opts)
        if (v == o) return true;
    return false;
}

// Printable, no quotes or backslashes or control characters (the files are shell-sourced), bounded
bool plain_text(const std::string& v, size_t max) {
    if (v.size() > max) return false;
    for (unsigned char c : v)
        if (c < 0x20 || c == 0x7f || c == '"' || c == '\\' || c == '`' || c == '$') return false;
    return true;
}

bool ipv4(const std::string& v) {
    int parts = 0;
    size_t i = 0;
    while (i <= v.size()) {
        size_t j = v.find('.', i);
        if (j == std::string::npos) j = v.size();
        int x;
        if (j == i || j - i > 3 || !digits(v.substr(i, j - i)) || !parse_int(v.substr(i, j - i), 0, 255, &x)) return false;
        parts++;
        i = j + 1;
        if (j == v.size()) break;
    }
    return parts == 4;
}

bool hostname_ok(const std::string& v) {
    if (v.empty() || v.size() > 63 || v.front() == '-' || v.back() == '-') return false;
    for (unsigned char c : v)
        if (!std::isalnum(c) && c != '-') return false;
    return true;
}

bool host_list_ok(const std::string& v) {   // NTP servers: names or addresses, space-separated
    if (v.size() > 200) return false;
    for (unsigned char c : v)
        if (!std::isalnum(c) && c != '.' && c != '-' && c != ' ') return false;
    // no name starting with '-' or '.' (ntpd would take "-q" as an option)
    for (size_t i = 0; i < v.size(); i++)
        if ((v[i] == '-' || v[i] == '.') && (i == 0 || v[i - 1] == ' ')) return false;
    return true;
}

// SHA-1 (FIPS 180-4), for WPA2's PBKDF2 only
struct Sha1 {
    uint32_t h[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
    uint8_t buf[64];
    size_t n = 0;
    uint64_t total = 0;
    static uint32_t rol(uint32_t x, int k) { return (x << k) | (x >> (32 - k)); }
    void block(const uint8_t* p) {
        uint32_t w[80];
        for (int i = 0; i < 16; i++) w[i] = uint32_t(p[4 * i]) << 24 | uint32_t(p[4 * i + 1]) << 16 | uint32_t(p[4 * i + 2]) << 8 | p[4 * i + 3];
        for (int i = 16; i < 80; i++) w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; i++) {
            uint32_t f, k;
            if (i < 20) { f = (b & c) | (~b & d); k = 0x5A827999; }
            else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1; }
            else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDC; }
            else { f = b ^ c ^ d; k = 0xCA62C1D6; }
            uint32_t t = rol(a, 5) + f + e + k + w[i];
            e = d; d = c; c = rol(b, 30); b = a; a = t;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
    }
    void update(const uint8_t* p, size_t len) {
        total += len;
        while (len) {
            size_t k = std::min(len, sizeof buf - n);
            std::memcpy(buf + n, p, k);
            n += k; p += k; len -= k;
            if (n == 64) { block(buf); n = 0; }
        }
    }
    void final(uint8_t out[20]) {
        uint64_t bits = total * 8;
        uint8_t pad = 0x80;
        update(&pad, 1);
        uint8_t z = 0;
        while (n != 56) update(&z, 1);
        uint8_t l[8];
        for (int i = 0; i < 8; i++) l[i] = static_cast<uint8_t>(bits >> (56 - 8 * i));
        update(l, 8);
        for (int i = 0; i < 5; i++) for (int j = 0; j < 4; j++) out[4 * i + j] = static_cast<uint8_t>(h[i] >> (24 - 8 * j));
    }
};

void hmac_sha1(const std::string& key, const uint8_t* msg, size_t len, uint8_t out[20]) {
    uint8_t k[64] = {}, ipad[64], opad[64], inner[20];
    if (key.size() > 64) { Sha1 s; s.update(reinterpret_cast<const uint8_t*>(key.data()), key.size()); s.final(k); }
    else std::memcpy(k, key.data(), key.size());
    for (int i = 0; i < 64; i++) { ipad[i] = k[i] ^ 0x36; opad[i] = k[i] ^ 0x5c; }
    Sha1 a; a.update(ipad, 64); a.update(msg, len); a.final(inner);
    Sha1 b; b.update(opad, 64); b.update(inner, 20); b.final(out);
}

bool wifi_ssid_ok(const std::string& s) { return !s.empty() && s.size() <= 32; }

// A WPA passphrase: 8 to 63 printable ASCII characters (802.11i), or a key of 64 hex digits
bool wifi_pass_ok(const std::string& p) {
    if (p.size() == 64) { std::string b; return hex_decode(p, &b); }
    if (p.size() < 8 || p.size() > 63) return false;
    for (unsigned char c : p) if (c < 32 || c > 126) return false;
    return true;
}

}  // namespace

std::string hex_encode(const std::string& bytes) {
    static const char* d = "0123456789abcdef";
    std::string o;
    for (unsigned char c : bytes) { o += d[c >> 4]; o += d[c & 15]; }
    return o;
}

bool hex_decode(const std::string& hex, std::string* out) {
    if (hex.size() % 2) return false;
    std::string o;
    for (size_t i = 0; i < hex.size(); i += 2) {
        auto v = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
        int a = v(hex[i]), b = v(hex[i + 1]);
        if (a < 0 || b < 0) return false;
        o += static_cast<char>(a * 16 + b);
    }
    *out = o;
    return true;
}

std::string wpa_psk_hex(const std::string& passphrase, const std::string& ssid) {
    if (passphrase.size() == 64) return passphrase;      // a key already
    uint8_t out[40];
    for (uint32_t blk = 1; blk <= 2; blk++) {             // two 20-byte blocks, 32 bytes kept
        std::string salt = ssid;
        salt += static_cast<char>(blk >> 24); salt += static_cast<char>(blk >> 16);
        salt += static_cast<char>(blk >> 8); salt += static_cast<char>(blk);
        uint8_t u[20], t[20];
        hmac_sha1(passphrase, reinterpret_cast<const uint8_t*>(salt.data()), salt.size(), u);
        std::memcpy(t, u, 20);
        for (int i = 1; i < 4096; i++) {
            hmac_sha1(passphrase, u, 20, u);
            for (int j = 0; j < 20; j++) t[j] ^= u[j];
        }
        std::memcpy(out + 20 * (blk - 1), t, 20);
    }
    return hex_encode(std::string(reinterpret_cast<char*>(out), 32));
}

std::map<std::string, std::string> conf_read(const std::string& path, bool* found) {
    std::map<std::string, std::string> kv;
    FILE* f = std::fopen(path.c_str(), "r");
    if (found) *found = f != nullptr;
    if (!f) return kv;
    char line[512];
    while (std::fgets(line, sizeof line, f)) {
        std::string l = trim(line);
        if (l.empty() || l[0] == '#') continue;
        size_t eq = l.find('=');
        if (eq == std::string::npos || eq == 0) continue;
        std::string k = trim(l.substr(0, eq)), v = trim(l.substr(eq + 1));
        if (v.size() >= 2 && v.front() == '"' && v.back() == '"') v = v.substr(1, v.size() - 2);
        kv[k] = v;
    }
    std::fclose(f);
    return kv;
}

bool conf_write(const std::string& path, const std::vector<std::pair<std::string, std::string>>& kv,
                const char* header, unsigned mode) {
    std::string tmp = path + ".tmp";
    int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, mode);
    if (fd < 0) return false;
    std::string out = std::string("# ") + header + "\n";
    for (auto& [k, v] : kv) {
        bool quote = v.empty() || v.find_first_of(" #'") != std::string::npos;
        out += k + "=" + (quote ? "\"" + v + "\"" : v) + "\n";
    }
    bool ok = ::write(fd, out.data(), out.size()) == static_cast<ssize_t>(out.size()) && fsync(fd) == 0;
    ::close(fd);
    if (ok) ok = ::rename(tmp.c_str(), path.c_str()) == 0;
    if (!ok) ::unlink(tmp.c_str());
    return ok;
}

std::vector<std::string> settings_apply(Settings& s, const std::map<std::string, std::string>& kv,
                                        std::string* errors) {
    std::vector<std::string> changed;
    auto bad = [&](const std::string& k, const char* why) {
        if (errors) *errors += k + ": " + why + "\n";
    };
    for (auto& [k, raw] : kv) {
        std::string v = trim(raw);
        Settings before = s;
        int n;
        bool b;
        if (k == "name") {
            if (v.empty() || !plain_text(v, 63)) { bad(k, "1-63 characters, no quotes, backslashes or $"); continue; }
            s.name = v;
        } else if (k == "input") {
            if (!one_of(v, {"auto", "rca", "optical", "coax"})) { bad(k, "auto, rca, optical or coax"); continue; }
            s.input = v;
        } else if (k == "auto_priority") {
            if (!one_of(v, {"optical", "coax"})) { bad(k, "optical or coax"); continue; }
            s.auto_priority = v;
        } else if (k == "line_in") {
            if (!parse_bool(v, &b)) { bad(k, "on or off"); continue; }
            s.line_in = b;
        } else if (k == "signal_threshold") {
            if (!parse_int(v, -90, -10, &n)) { bad(k, "-90 to -10 dBFS"); continue; }
            s.signal_threshold = n;
        } else if (k == "signal_hold") {
            if (!parse_int(v, 1, 600, &n)) { bad(k, "1 to 600 seconds"); continue; }
            s.signal_hold = n;
        } else if (k == "line_out") {
            if (!one_of(v, {"variable", "fixed"})) { bad(k, "variable or fixed"); continue; }
            s.line_out = v;
        } else if (k == "line_out_level") {
            if (!parse_int(v, 0, 100, &n)) { bad(k, "0 to 100 %"); continue; }
            s.line_out_level = n;
        } else if (k == "max_volume") {
            if (!parse_int(v, 10, 100, &n)) { bad(k, "10 to 100 %"); continue; }
            s.max_volume = n;
        } else if (k == "sub_out") {
            if (!one_of(v, {"lowpass", "full", "off"})) { bad(k, "lowpass, full or off"); continue; }
            s.sub_out = v;
        } else if (k == "sub_crossover") {
            if (!parse_int(v, 40, 200, &n)) { bad(k, "40 to 200 Hz"); continue; }
            s.sub_crossover = n;
        } else if (k == "sub_level") {
            if (!parse_int(v, -12, 12, &n)) { bad(k, "-12 to +12 dB"); continue; }
            s.sub_level = n;
        } else if (k == "sub_polarity") {
            if (!one_of(v, {"normal", "inverted"})) { bad(k, "normal or inverted"); continue; }
            s.sub_polarity = v;
        } else if (k == "mains_highpass") {
            if (!parse_bool(v, &b)) { bad(k, "on or off"); continue; }
            s.mains_highpass = b;
        } else if (k == "startup_volume") {
            if (v != "last" && !parse_int(v, 0, 100, &n)) { bad(k, "last, or 0 to 100 %"); continue; }
            s.startup_volume = v;
        } else if (k == "knob_step") {
            if (!parse_int(v, 1, 10, &n)) { bad(k, "1 to 10"); continue; }
            s.knob_step = n;
        } else if (k == "button") {
            if (!one_of(v, {"play_pause", "mute", "none"})) { bad(k, "play_pause, mute or none"); continue; }
            s.button = v;
        } else if (k == "led_brightness") {
            if (!parse_int(v, 0, 100, &n)) { bad(k, "0 to 100 %"); continue; }
            s.led_brightness = n;
        } else if (k == "led_volume") {
            if (!parse_bool(v, &b)) { bad(k, "on or off"); continue; }
            s.led_volume = b;
        } else if (k == "improv") {
            if (!parse_bool(v, &b)) { bad(k, "on or off"); continue; }
            s.improv = b;
        } else if (k == "time_source") {
            if (!one_of(v, {"auto", "ntp", "ha"})) { bad(k, "auto, ntp or ha"); continue; }
            s.time_source = v;
        } else if (k == "web_password") {
            if (!plain_text(raw, 64)) { bad(k, "up to 64 characters, no quotes, backslashes or $"); continue; }
            s.web_password = raw;   // not trimmed: spaces are the owner's
        } else {
            bad(k, "unknown setting");
            continue;
        }
        if (settings_pairs(before) != settings_pairs(s)) changed.push_back(k);
    }
    return changed;
}

std::vector<std::pair<std::string, std::string>> settings_pairs(const Settings& s) {
    return {
        {"name", s.name},
        {"input", s.input},
        {"auto_priority", s.auto_priority},
        {"line_in", s.line_in ? "on" : "off"},
        {"signal_threshold", std::to_string(s.signal_threshold)},
        {"signal_hold", std::to_string(s.signal_hold)},
        {"line_out", s.line_out},
        {"line_out_level", std::to_string(s.line_out_level)},
        {"max_volume", std::to_string(s.max_volume)},
        {"sub_out", s.sub_out},
        {"sub_crossover", std::to_string(s.sub_crossover)},
        {"sub_level", std::to_string(s.sub_level)},
        {"sub_polarity", s.sub_polarity},
        {"mains_highpass", s.mains_highpass ? "on" : "off"},
        {"startup_volume", s.startup_volume},
        {"knob_step", std::to_string(s.knob_step)},
        {"button", s.button},
        {"led_brightness", std::to_string(s.led_brightness)},
        {"led_volume", s.led_volume ? "on" : "off"},
        {"time_source", s.time_source},
        {"improv", s.improv ? "on" : "off"},
        {"web_password", s.web_password},
    };
}

bool settings_load(Settings& s, const std::string& path) {
    bool found = false;
    auto kv = conf_read(path, &found);
    if (!found) return true;
    std::string errors;
    settings_apply(s, kv, &errors);
    if (!errors.empty()) std::fprintf(stderr, "settings: %s: ignored:\n%s", path.c_str(), errors.c_str());
    return errors.empty();
}

bool settings_save(const Settings& s, const std::string& path) {
    return conf_write(path, settings_pairs(s), "sendspin-link settings (the web page writes this file; KEY=value)", 0600);
}

bool network_apply(NetworkSettings& n, const std::map<std::string, std::string>& kv, std::string* errors) {
    NetworkSettings t = n;
    std::string err;
    bool want_static = false;
    for (auto& [k, raw] : kv) {
        std::string v = trim(raw);
        if (k == "hostname") {
            if (!hostname_ok(v)) err += "hostname: letters, digits and -, up to 63\n";
            else t.hostname = v;
        } else if (k == "address") {
            if (!v.empty()) {
                size_t sl = v.find('/');
                int prefix;
                if (sl == std::string::npos || !ipv4(v.substr(0, sl)) || !digits(v.substr(sl + 1)) || !parse_int(v.substr(sl + 1), 8, 30, &prefix)) {
                    err += "address: a.b.c.d/prefix (prefix 8-30), or empty for DHCP\n";
                    continue;
                }
            }
            t.address = v;
        } else if (k == "gateway" || k == "dns") {
            if (!v.empty() && !ipv4(v)) { err += k + ": an IPv4 address\n"; continue; }
            (k == "gateway" ? t.gateway : t.dns) = v;
        } else if (k == "ntp") {
            if (!host_list_ok(v)) err += "ntp: names or addresses separated by spaces\n";
            else t.ntp = v;
        } else if (k == "mode") {
            if (v == "dhcp") { t.address.clear(); t.gateway.clear(); t.dns.clear(); }
            else if (v == "static") want_static = true;
            else err += "mode: dhcp or static\n";
        } else if (k == "connection") {
            if (v != "auto" && v != "ethernet" && v != "wifi") err += "connection: auto, ethernet or wifi\n";
            else t.connection = v;
        } else if (k == "wifi_country") {
            std::string c;
            for (char ch : v) c += static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
            if (c.size() != 2 || !std::isupper(static_cast<unsigned char>(c[0])) || !std::isupper(static_cast<unsigned char>(c[1])))
                err += "wifi_country: two letters (ISO 3166), such as US or DE\n";
            else t.wifi_country = c;
        } else if (k == "wifi_ssid" || k == "wifi_password" || k == "wifi_open") {
            // after the loop: the key depends on the name, and the fields come in any order
        } else {
            err += k + ": unknown setting\n";
        }
    }
    if (auto it = kv.find("wifi_ssid"); it != kv.end()) {
        // the name as typed (spaces are part of a name: not trimmed); the password only where given, else the saved
        // key for the same network; an open network only when asked for
        const std::string& ssid = it->second;
        auto pw = kv.find("wifi_password");
        auto op = kv.find("wifi_open");
        bool open = op != kv.end() && (op->second == "on" || op->second == "1" || op->second == "true");
        std::string pass = pw != kv.end() ? pw->second : "";
        if (ssid.empty()) {
            t.wifi_ssid.clear();
            t.wifi_psk.clear();
            t.wifi_pass.clear();
        } else if (!wifi_ssid_ok(ssid)) {
            err += "wifi_ssid: 1 to 32 bytes\n";
        } else if (open) {
            t.wifi_ssid = ssid;
            t.wifi_psk.clear();
            t.wifi_pass.clear();
        } else if (!pass.empty()) {
            if (!wifi_pass_ok(pass)) err += "wifi_password: 8 to 63 characters (or a 64-digit hex key)\n";
            else {
                t.wifi_ssid = ssid;
                t.wifi_psk = wpa_psk_hex(pass, ssid);
                t.wifi_pass = pass.size() == 64 ? "" : pass;      // a key gives WPA2 only: SAE needs the passphrase
            }
        } else if (ssid == n.wifi_ssid && !n.wifi_psk.empty()) {
            t.wifi_ssid = ssid;            // the saved key stays
        } else {
            err += "wifi_password: needed for a new network (or choose an open network)\n";
        }
    }
    if (err.empty() && t.connection == "wifi" && t.wifi_ssid.empty()) err += "connection: Wi-Fi needs a network\n";
    if (err.empty() && want_static && t.address.empty()) err += "address: needed for a static address\n";
    if (err.empty() && !t.address.empty() && t.gateway.empty()) err += "gateway: needed with a static address\n";
    if (!err.empty()) { if (errors) *errors += err; return false; }
    n = t;
    return true;
}

std::vector<std::pair<std::string, std::string>> network_pairs(const NetworkSettings& n) {
    std::vector<std::pair<std::string, std::string>> kv = {{"HOSTNAME", n.hostname}};
    if (!n.address.empty()) {
        kv.push_back({"ADDRESS", n.address});
        kv.push_back({"GATEWAY", n.gateway});
        if (!n.dns.empty()) kv.push_back({"DNS", n.dns});
    }
    kv.push_back({"NTP", n.ntp});
    if (n.connection != "auto") kv.push_back({"CONNECTION", n.connection});
    if (!n.wifi_ssid.empty()) {
        kv.push_back({"WIFI_SSID", hex_encode(n.wifi_ssid)});
        kv.push_back({"WIFI_PSK", n.wifi_psk});
        if (!n.wifi_pass.empty()) kv.push_back({"WIFI_PASS", hex_encode(n.wifi_pass)});
    }
    kv.push_back({"WIFI_COUNTRY", n.wifi_country});
    return kv;
}

void network_load(NetworkSettings& n, const std::string& path) {
    auto kv = conf_read(path);
    if (auto it = kv.find("HOSTNAME"); it != kv.end() && hostname_ok(it->second)) n.hostname = it->second;
    if (auto it = kv.find("ADDRESS"); it != kv.end()) n.address = it->second;
    if (auto it = kv.find("GATEWAY"); it != kv.end()) n.gateway = it->second;
    if (auto it = kv.find("DNS"); it != kv.end()) n.dns = it->second;
    if (auto it = kv.find("NTP"); it != kv.end()) n.ntp = it->second;
    if (auto it = kv.find("CONNECTION"); it != kv.end() && (it->second == "ethernet" || it->second == "wifi")) n.connection = it->second;
    if (auto it = kv.find("WIFI_SSID"); it != kv.end()) {
        std::string ssid;
        if (hex_decode(it->second, &ssid) && wifi_ssid_ok(ssid)) n.wifi_ssid = ssid;
    }
    if (auto it = kv.find("WIFI_PSK"); it != kv.end() && it->second.size() == 64 && !n.wifi_ssid.empty()) n.wifi_psk = it->second;
    if (auto it = kv.find("WIFI_COUNTRY"); it != kv.end() && it->second.size() == 2 &&
        std::isupper(static_cast<unsigned char>(it->second[0])) && std::isupper(static_cast<unsigned char>(it->second[1])))
        n.wifi_country = it->second;
    if (auto it = kv.find("WIFI_PASS"); it != kv.end() && !n.wifi_psk.empty()) {
        std::string pass;
        if (hex_decode(it->second, &pass) && wifi_pass_ok(pass)) n.wifi_pass = pass;
    }
}

std::string json_str(const std::string& s) {
    std::string o = "\"";
    for (unsigned char c : s) {
        switch (c) {
            case '"': o += "\\\""; break;
            case '\\': o += "\\\\"; break;
            case '\n': o += "\\n"; break;
            case '\r': o += "\\r"; break;
            case '\t': o += "\\t"; break;
            default:
                if (c < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", c); o += b; }
                else o += static_cast<char>(c);
        }
    }
    return o + "\"";
}
