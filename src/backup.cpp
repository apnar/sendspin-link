// sendspin-link: settings backup and restore (backup.h)
#include "backup.h"

#include <algorithm>
#include <sstream>
#include <vector>

#include "util/text.h"

namespace {

std::string line(const std::string& k, const std::string& v) {
    bool quote = v.empty() || v.find_first_of(" #'") != std::string::npos;
    return k + "=" + (quote ? "\"" + v + "\"" : v) + "\n";
}

bool is_secret(const std::string& k) { return k == "web_password" || k == "WIFI_PSK" || k == "WIFI_PASS"; }

}  // namespace

std::string backup_text(const Settings& s, const NetworkSettings* n, bool secrets, const std::string& version,
                        const std::string& date, const std::string& unit) {
    std::string name = s.name;
    for (char& c : name)
        if (c == '\n' || c == '\r' || c == ';') c = ' ';
    std::string out = "# sendspin-link backup: " + version + ", " + name + ", " + date;
    if (!unit.empty()) out += "; unit " + unit;
    out += "\n";
    out += secrets ? "# With the passwords: keep it private.\n"
                   : "# Without the passwords (the page has none): Wi-Fi keeps the key the Link has for the same network.\n";
    out += "[settings]\n";
    for (const auto& [k, v] : settings_pairs(s))
        if (secrets || !is_secret(k)) out += line(k, v);
    if (n) {
        out += "[network]\n";
        // (an empty Wi-Fi key is an open network, not a secret: without it the restore could not tell)
        for (const auto& [k, v] : network_pairs(*n))
            if (secrets || !is_secret(k) || v.empty()) out += line(k, v);
    }
    return out;
}

bool backup_parse(const std::string& text, std::map<std::string, std::string>* settings,
                  std::map<std::string, std::string>* network, std::string* err, std::string* unit) {
    if (unit) unit->clear();
    std::map<std::string, std::string>* into = nullptr;
    bool header = false;
    std::istringstream in(text);
    std::string raw;
    int no = 0;
    while (std::getline(in, raw)) {
        no++;
        std::string l = sl::trim(raw);
        // a backup is plain text, one KEY=value a line: a control character (a lone carriage return, say) is not
        // ours, and is refused rather than passed on into a value
        if (std::any_of(l.begin(), l.end(), [](char c) {
                const auto u = static_cast<unsigned char>(c);
                return (u < 0x20 && u != '\t') || u == 0x7f;
            })) {
            if (err) *err = "line " + std::to_string(no) + ": a control character";
            return false;
        }
        if (no == 1 && l.rfind("# sendspin-link backup", 0) == 0) {
            header = true;
            if (size_t u = l.rfind("; unit "); unit && u != std::string::npos) *unit = sl::trim(l.substr(u + 7));
        }
        if (l.empty() || l[0] == '#') continue;
        if (l == "[settings]") { into = settings; continue; }
        if (l == "[network]") { into = network; continue; }
        size_t eq = l.find('=');
        if (!into || eq == std::string::npos || eq == 0) {
            if (err) *err = "line " + std::to_string(no) + ": not KEY=value in a [settings] or [network] section";
            return false;
        }
        std::string k = sl::trim(l.substr(0, eq)), v = sl::trim(l.substr(eq + 1));
        if (v.size() >= 2 && v.front() == '"' && v.back() == '"') v = v.substr(1, v.size() - 2);
        (*into)[k] = v;
    }
    if (!header) {
        if (err) *err = "not a sendspin-link backup (its first line says so)";
        return false;
    }
    return true;
}

std::map<std::string, std::string> backup_network_form(const std::map<std::string, std::string>& net,
                                                       const std::string& current_ssid, std::string* note) {
    std::map<std::string, std::string> f;
    auto get = [&](const char* k) -> const std::string* {
        auto it = net.find(k);
        return it == net.end() ? nullptr : &it->second;
    };
    if (auto v = get("HOSTNAME")) f["hostname"] = *v;
    if (auto v = get("ADDRESS"); v && !v->empty()) {
        f["mode"] = "static";
        f["address"] = *v;
        f["gateway"] = get("GATEWAY") ? *get("GATEWAY") : "";
        f["dns"] = get("DNS") ? *get("DNS") : "";
    } else {
        f["mode"] = "dhcp";
    }
    if (auto v = get("NTP")) f["ntp"] = *v;
    f["connection"] = get("CONNECTION") ? *get("CONNECTION") : "auto";
    f["ipv6"] = get("IPV6") && *get("IPV6") == "off" ? "off" : "on";
    if (auto v = get("WIFI_COUNTRY")) f["wifi_country"] = *v;

    const std::string* hex = get("WIFI_SSID");
    std::string ssid;
    if (!hex) {
        f["wifi_ssid"] = "";   // no Wi-Fi in the backup: none after the restore
        return f;
    }
    if (!sl::hex_decode(*hex, &ssid) || ssid.empty()) {
        f["wifi_ssid"] = "\x01";   // network_apply refuses it: "wifi_ssid: ..." names the problem
        return f;
    }
    const std::string* pass = get("WIFI_PASS");
    const std::string* psk = get("WIFI_PSK");
    std::string p;
    if (pass && !pass->empty() && sl::hex_decode(*pass, &p)) {
        f["wifi_ssid"] = ssid;
        f["wifi_password"] = p;
    } else if (psk && !psk->empty()) {
        f["wifi_ssid"] = ssid;
        f["wifi_password"] = *psk;   // the 64-digit key itself
    } else if (psk) {
        f["wifi_ssid"] = ssid;       // saved as an open network
        f["wifi_open"] = "on";
    } else if (ssid == current_ssid) {
        f["wifi_ssid"] = ssid;       // the key the Link has for it now
    } else if (note) {
        *note = "The backup has no Wi-Fi password for its network, so the Wi-Fi was left as it is.";
    }
    return f;
}
