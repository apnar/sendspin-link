// The backup restore's parser (backup.cpp): a file anyone on the LAN can send to /api/restore while the page has no
// password.  Input: the file's text.  Checked beyond the sanitizers: a file that parses yields only keys of KEY=value
// form (no line breaks or '=' in a key, no line break in a value), and its [network] pairs turned into the page's form
// fields (backup_network_form) hold no line break either but the hex-decoded Wi-Fi name and password (network.conf
// is one KEY=value a line, sourced as shell; those two go there hex-encoded).  A control character anywhere: refused
#include <cstdint>
#include <cstdlib>
#include <map>
#include <string>

#include "backup.h"

static bool clean_key(const std::string& k) {
    return !k.empty() && k.find_first_of("=\r\n") == std::string::npos;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    const std::string text(reinterpret_cast<const char*>(data), size);
    std::map<std::string, std::string> set, net;
    std::string err, unit;
    if (!backup_parse(text, &set, &net, &err, &unit)) return 0;
    for (const auto* m : {&set, &net})
        for (const auto& [k, v] : *m)
            if (!clean_key(k) || v.find_first_of("\r\n") != std::string::npos) std::abort();
    if (unit.find_first_of("\r\n") != std::string::npos) std::abort();
    std::string note;
    // (the Wi-Fi name and password come hex-decoded and may hold any byte, as 802.11 allows: link-net stores them
    // hex-encoded again; every other field is one line)
    for (const auto& [k, v] : backup_network_form(net, "home", &note))
        if (!clean_key(k) || (k != "wifi_ssid" && k != "wifi_password" && v.find_first_of("\r\n") != std::string::npos))
            std::abort();
    return 0;
}
