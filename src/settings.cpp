// sendspin-link: settings files (settings.h)
#include "settings.h"

#include "wpa_psk.h"

#include "util/fs.h"
#include "util/log.h"
#include "util/text.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

// Error lists: one error a line, no line end after the last (settings.h)
void add_error(std::string& list, const std::string& e) {
    if (!list.empty()) list += '\n';
    list += e;
}

using sl::hex_decode;
using sl::hex_encode;
using sl::trim;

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

bool repo_ok(const std::string& v) {   // owner/name: letters, digits, . _ - in each, one slash
    size_t slash = v.find('/');
    if (slash == 0 || slash == std::string::npos || slash + 1 >= v.size() || v.find('/', slash + 1) != std::string::npos)
        return false;
    for (char c : v)
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '_' || c == '-' || c == '/')) return false;
    // (neither part starts with a dot, no "..": as link-update's own check)
    return v[0] != '.' && v[slash + 1] != '.' && v.find("..") == std::string::npos;
}

bool pubkey_ok(const std::string& v) {   // minisign: 56 base64 characters, 42 bytes: "Ed", the key id, the key
    // ("Ed" encodes as "RW" and a third character from Q to T)
    if (v.size() != 56 || v.compare(0, 2, "RW") != 0 || v[2] < 'Q' || v[2] > 'T') return false;
    for (char c : v)
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '+' || c == '/')) return false;
    return true;
}

bool host_port_ok(const std::string& v) {   // a name or address, :port optional (1..65535)
    size_t c = v.rfind(':');
    std::string h = c == std::string::npos ? v : v.substr(0, c);
    if (c != std::string::npos) {
        int port;
        if (!parse_int(v.substr(c + 1), 1, 65535, &port)) return false;
    }
    if (h.empty() || h.size() > 253 || h.front() == '.' || h.front() == '-') return false;
    for (unsigned char ch : h)
        if (!std::isalnum(ch) && ch != '-' && ch != '.') return false;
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

bool wifi_ssid_ok(const std::string& s) { return !s.empty() && s.size() <= 32; }

// A WPA passphrase: 8 to 63 printable ASCII characters (802.11i), or a key of 64 hex digits
bool wifi_pass_ok(const std::string& p) {
    if (p.size() == 64) { std::string b; return hex_decode(p, &b); }
    if (p.size() < 8 || p.size() > 63) return false;
    for (unsigned char c : p) if (c < 32 || c > 126) return false;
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
    std::string out = std::string("# ") + header + "\n";
    for (const auto& [k, v] : kv) {
        bool quote = v.empty() || v.find_first_of(" #'") != std::string::npos;
        out += k + "=" + (quote ? "\"" + v + "\"" : v) + "\n";
    }
    return sl::fs::write_atomic(path, out, mode);
}

std::vector<std::string> settings_apply(Settings& s, const std::map<std::string, std::string>& kv,
                                        std::string* errors) {
    std::vector<std::string> changed;
    auto bad = [&](const std::string& k, const std::string& why) {
        if (errors) add_error(*errors, k + ": " + why);
    };
    for (const auto& [k, raw] : kv) {
        const SettingDef* d = setting_def(k);
        if (!d) {
            bad(k, "unknown setting");
            continue;
        }
        const std::string v = trim(raw);
        const std::string before = setting_get(s, *d);
        int n;
        bool b;
        switch (d->type) {
            case SettingDef::TEXT:
                if (v.empty() || !plain_text(v, static_cast<size_t>(d->hi))) {
                    bad(k, "1-" + std::to_string(d->hi) + " characters, no quotes, backslashes or $");
                    continue;
                }
                s.*d->str = v;
                break;
            case SettingDef::PASSWORD:
                if (!plain_text(raw, static_cast<size_t>(d->hi))) {
                    bad(k, "up to " + std::to_string(d->hi) + " characters, no quotes, backslashes or $");
                    continue;
                }
                s.*d->str = raw;   // not trimmed: spaces are the owner's
                break;
            case SettingDef::BOOL:
                if (!parse_bool(v, &b)) { bad(k, "on or off"); continue; }
                s.*d->flag = b;
                break;
            case SettingDef::INT:
                if (!parse_int(v, d->lo, d->hi, &n)) { bad(k, d->range); continue; }
                s.*d->num = n;
                break;
            case SettingDef::CHOICE: {
                bool ok = false;
                std::string list;
                for (size_t i = 0; i < d->choices.size(); i++) {
                    ok |= v == d->choices[i].value;
                    list += (i == 0 ? "" : i + 1 == d->choices.size() ? " or " : ", ") + std::string(d->choices[i].value);
                }
                if (!ok) { bad(k, list); continue; }
                s.*d->str = v;
                break;
            }
            case SettingDef::HOST:
                if (v.size() > static_cast<size_t>(d->hi) || (!v.empty() && !host_port_ok(v))) {
                    bad(k, "empty, or a host name or address, :port optional");
                    continue;
                }
                s.*d->str = v;
                break;
            case SettingDef::REPO:
                if (v.size() > static_cast<size_t>(d->hi) || (!v.empty() && !repo_ok(v))) {
                    bad(k, "empty (the project's), or a GitHub repository, owner/name");
                    continue;
                }
                s.*d->str = v;
                break;
            case SettingDef::PUBKEY:
                if (v.size() > static_cast<size_t>(d->hi) || (!v.empty() && !pubkey_ok(v))) {
                    bad(k, "empty, or a minisign public key (the line that starts with RW)");
                    continue;
                }
                s.*d->str = v;
                break;
            case SettingDef::LAST_OR_INT:
                if (v != "last" && !parse_int(v, d->lo, d->hi, &n)) {
                    bad(k, "last, or " + std::to_string(d->lo) + " to " + std::to_string(d->hi) + " %");
                    continue;
                }
                s.*d->str = v;
                break;
        }
        if (setting_get(s, *d) != before) changed.push_back(k);
    }
    return changed;
}

std::vector<std::pair<std::string, std::string>> settings_pairs(const Settings& s) {
    std::vector<std::pair<std::string, std::string>> v;
    for (const auto& d : settings_schema()) v.emplace_back(d.key, setting_get(s, d));
    return v;
}

bool settings_load(Settings& s, const std::string& path) {
    bool found = false;
    auto kv = conf_read(path, &found);
    if (!found) return true;
    std::string errors;
    settings_apply(s, kv, &errors);
    if (!errors.empty()) LOGW("settings", "%s: ignored: %s", path.c_str(), one_line(errors).c_str());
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
            if (!hostname_ok(v)) add_error(err, "hostname: letters, digits and -, up to 63");
            else t.hostname = v;
        } else if (k == "address") {
            if (!v.empty()) {
                size_t sl = v.find('/');
                int prefix;
                if (sl == std::string::npos || !ipv4(v.substr(0, sl)) || !digits(v.substr(sl + 1)) || !parse_int(v.substr(sl + 1), 8, 30, &prefix)) {
                    add_error(err, "address: a.b.c.d/prefix (prefix 8-30), or empty for DHCP");
                    continue;
                }
            }
            t.address = v;
        } else if (k == "gateway" || k == "dns") {
            if (!v.empty() && !ipv4(v)) { add_error(err, k + ": an IPv4 address"); continue; }
            (k == "gateway" ? t.gateway : t.dns) = v;
        } else if (k == "ntp") {
            if (!host_list_ok(v)) add_error(err, "ntp: names or addresses separated by spaces");
            else t.ntp = v;
        } else if (k == "mode") {
            if (v == "dhcp") { t.address.clear(); t.gateway.clear(); t.dns.clear(); }
            else if (v == "static") want_static = true;
            else add_error(err, "mode: dhcp or static");
        } else if (k == "connection") {
            if (v != "auto" && v != "ethernet" && v != "wifi") add_error(err, "connection: auto, ethernet or wifi");
            else t.connection = v;
        } else if (k == "ipv6") {
            if (v != "on" && v != "off") add_error(err, "ipv6: on or off");
            else t.ipv6 = v;
        } else if (k == "wifi_country") {
            std::string c;
            for (char ch : v) c += static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
            if (c.size() != 2 || !std::isupper(static_cast<unsigned char>(c[0])) || !std::isupper(static_cast<unsigned char>(c[1])))
                add_error(err, "wifi_country: two letters (ISO 3166), such as US or DE");
            else t.wifi_country = c;
        } else if (k == "wifi_ssid" || k == "wifi_password" || k == "wifi_open") {
            // after the loop: the key depends on the name, and the fields come in any order
        } else {
            add_error(err, k + ": unknown setting");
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
            add_error(err, "wifi_ssid: 1 to 32 bytes");
        } else if (open) {
            t.wifi_ssid = ssid;
            t.wifi_psk.clear();
            t.wifi_pass.clear();
        } else if (!pass.empty()) {
            if (!wifi_pass_ok(pass)) add_error(err, "wifi_password: 8 to 63 characters (or a 64-digit hex key)");
            else {
                t.wifi_ssid = ssid;
                t.wifi_psk = wpa_psk_hex(pass, ssid);
                t.wifi_pass = pass.size() == 64 ? "" : pass;      // a key gives WPA2 only: SAE needs the passphrase
            }
        } else if (ssid == n.wifi_ssid && !n.wifi_psk.empty()) {
            t.wifi_ssid = ssid;            // the saved key stays
        } else {
            add_error(err, "wifi_password: needed for a new network (or choose an open network)");
        }
    }
    if (err.empty() && t.connection == "wifi" && t.wifi_ssid.empty()) add_error(err, "connection: Wi-Fi needs a network");
    if (err.empty() && want_static && t.address.empty()) add_error(err, "address: needed for a static address");
    if (err.empty() && !t.address.empty() && t.gateway.empty()) add_error(err, "gateway: needed with a static address");
    if (!err.empty()) {
        if (errors) add_error(*errors, err);
        return false;
    }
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
    if (n.ipv6 == "off") kv.push_back({"IPV6", "off"});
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
    if (auto it = kv.find("IPV6"); it != kv.end() && it->second == "off") n.ipv6 = "off";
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


std::string one_line(const std::string& errors) {
    std::string o = errors;
    for (size_t i = 0; (i = o.find('\n', i)) != std::string::npos;) o.replace(i, 1, "; ");
    return o;
}
