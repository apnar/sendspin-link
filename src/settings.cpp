// sendspin-link: settings files (settings.h)
#include "settings.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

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
    if (*end || x < lo || x > hi) return false;
    *out = static_cast<int>(x);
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
        if (j == i || j - i > 3 || !parse_int(v.substr(i, j - i), 0, 255, &x)) return false;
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
    return true;
}

}  // namespace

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
        {"startup_volume", s.startup_volume},
        {"knob_step", std::to_string(s.knob_step)},
        {"button", s.button},
        {"led_brightness", std::to_string(s.led_brightness)},
        {"led_volume", s.led_volume ? "on" : "off"},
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
                if (sl == std::string::npos || !ipv4(v.substr(0, sl)) || !parse_int(v.substr(sl + 1), 8, 30, &prefix)) {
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
        } else {
            err += k + ": unknown setting\n";
        }
    }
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
    return kv;
}

void network_load(NetworkSettings& n, const std::string& path) {
    auto kv = conf_read(path);
    if (auto it = kv.find("HOSTNAME"); it != kv.end() && hostname_ok(it->second)) n.hostname = it->second;
    if (auto it = kv.find("ADDRESS"); it != kv.end()) n.address = it->second;
    if (auto it = kv.find("GATEWAY"); it != kv.end()) n.gateway = it->second;
    if (auto it = kv.find("DNS"); it != kv.end()) n.dns = it->second;
    if (auto it = kv.find("NTP"); it != kv.end()) n.ntp = it->second;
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
