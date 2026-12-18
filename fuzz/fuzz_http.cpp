// The settings page's HTTP server (web_ui.cpp): one raw request per input.  The first byte picks whether a password
// is set (the Basic auth path); the rest is the request.
#include "fuzz_util.h"
#include "web_ui.h"

#include <string>

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    if (size < 1) return 0;
    const bool pw = data[0] & 1;
    WebUi::Handlers h;
    auto j = [] { return std::string("{}"); };
    auto jf = [](const std::map<std::string, std::string>& f) {
        std::string s = "{";
        for (auto& [k, v] : f) s += k.size() + v.size() > 0 ? "x" : "";
        return s + "}";
    };
    h.status_json = j; h.settings_json = [](bool) { return std::string("{}"); }; h.log_text = j; h.confirm_network = j; h.restart = j; h.reboot = j;
    h.forget_ha = j; h.wifi_scan = j;
    h.save_settings = jf; h.save_network = jf; h.wifi_test = jf;
    h.password = [pw] { return pw ? std::string("secret") : std::string(); };
    h.host_names = [] { return std::vector<std::string>{"echo-link"}; };
    WebUi web(0, h);
    over_socketpair(data + 1, size - 1, [&](int fd) { web.serve_fd(fd); }, false);
    return 0;
}
