// sendspin-link: the network through link-net (net_control.h)
#include "net_control.h"

#include <fcntl.h>
#include <unistd.h>

#include "util/clock.h"
#include "util/fs.h"
#include "util/log.h"
#include "util/netinfo.h"
#include "util/proc.h"
#include "util/text.h"

namespace {
constexpr const char* LINK_NET = "/usr/local/bin/link-net";
constexpr const char* HEADER = "the Link's network (link-net; the settings page writes this file)";
constexpr const char* PHONE_BUSY = "a phone is setting the network up: try again in a few minutes";
}  // namespace

NetworkSettings NetControl::load() const {
    NetworkSettings n;
    n.hostname = mdns_host_;
    network_load(n, netconf_);
    return n;
}

bool NetControl::on_trial() {
    return sl::fs::exists("/run/link-net.pending") || sl::fs::exists("/run/link-net.reverting");
}

std::string NetControl::page_url(const std::string& host) const {
    return "http://" + host + (web_port_ == 80 ? "" : ":" + std::to_string(web_port_)) + "/";
}

// link-net's test join of a network beside the active interface (the settings page's, and a phone's setup): its
// last line, "ok signal=.. freq=.. ip=.." or "fail <why>"; "" for no answer
std::string NetControl::test_run(const NetworkSettings& n) {
    // the key and the passphrase go to link-net in a file only root can read, not on its command line (which any
    // process can read in /proc for as long as the test runs); link-net reads and removes it
    std::string keyarg = "-";
    if (!n.wifi_psk.empty()) {
        static const char* kf = "/run/link-net.wifitest";
        unlink(kf);
        int fd = ::open(kf, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        if (fd < 0) return "fail cannot hand the key to link-net";
        std::string body = n.wifi_psk + "\n" + (n.wifi_pass.empty() ? "-" : sl::hex_encode(n.wifi_pass)) + "\n";
        bool wrote = ::write(fd, body.data(), body.size()) == static_cast<ssize_t>(body.size());
        ::close(fd);
        if (!wrote) {
            unlink(kf);
            return "fail cannot hand the key to link-net";
        }
        keyarg = std::string("@") + kf;
    }
    std::string out = sl::proc::capture({LINK_NET, "wifi-test", sl::hex_encode(n.wifi_ssid), keyarg}, 120);
    unlink("/run/link-net.wifitest");    // (link-net removes it; this covers a link-net that never got to it)
    return sl::proc::last_line(out);
}

// link-net scan: "signal<TAB>freq<TAB>security<TAB>ssid" a line, strongest first
std::vector<NetControl::ScanLine> NetControl::scan() {
    std::vector<ScanLine> v;
    if (!enabled_) return v;
    std::string out = sl::proc::capture({LINK_NET, "scan"}, 90);
    size_t pos = 0;
    while (pos < out.size()) {
        size_t nl = out.find('\n', pos);
        if (nl == std::string::npos) nl = out.size();
        std::string line = out.substr(pos, nl - pos);
        pos = nl + 1;
        size_t a = line.find('\t'), b = a == std::string::npos ? a : line.find('\t', a + 1),
               c = b == std::string::npos ? b : line.find('\t', b + 1);
        if (c == std::string::npos) continue;
        v.push_back({static_cast<int>(sl::to_long(line.substr(0, a), 0)),
                     static_cast<int>(sl::to_long(line.substr(a + 1, b - a - 1), 0)), line.substr(b + 1, c - b - 1),
                     line.substr(c + 1)});
    }
    return v;
}

std::string NetControl::save(const std::map<std::string, std::string>& form) {
    if (!enabled_) return sl::json_fail("no network settings in this build");
    std::unique_lock<std::mutex> nl(change_mu_, std::try_to_lock);
    if (!nl.owns_lock()) return sl::json_fail(busy());
    Holding h(change_by_, "the settings page is changing the network: try again in a moment");
    NetworkSettings n = load(), before = n;
    std::string err;
    if (!network_apply(n, form, &err)) return sl::json_fail(err);
    if (network_pairs(n) == network_pairs(before)) return sl::Json().add("ok", true).add("unchanged", true).str();
    // link-net makes the trial's marker atomically; the page sees it a moment after link-net starts, so a second save
    // in that moment is refused here too (the first's file is not yet moved into place)
    if (on_trial() || sl::mono_ms() - last_apply_ms_ < 10000)
        return sl::json_fail("a change is already on trial: confirm it or wait for it to go back");
    const std::string tmp = netconf_ + ".new";
    if (!conf_write(tmp, network_pairs(n), HEADER, 0600)) return sl::json_fail("could not write the network settings");
    LOGI("network", "trying %s", n.address.empty() ? "DHCP" : n.address.c_str());
    sl::proc::run({LINK_NET, "apply", tmp}, false);
    last_apply_ms_ = sl::mono_ms();
    // where to confirm from: a static address, or with DHCP the name announced now (a new host name is announced only
    // once confirmed: the player restarts under it then)
    std::string host = n.address.empty() ? mdns_host_ + ".local" : n.address.substr(0, n.address.find('/'));
    return sl::Json().add("ok", true).add("url", page_url(host)).add("confirm_within", 90).add("dhcp", n.address.empty()).str();
}

std::string NetControl::confirm() {
    if (!enabled_) return sl::json_ok(false);
    std::unique_lock<std::mutex> nl(change_mu_, std::try_to_lock);
    if (!nl.owns_lock()) return sl::json_ok(false);
    return sl::json_ok(sl::proc::run({LINK_NET, "confirm"}) == 0);
}

std::string NetControl::scan_json() {
    if (!enabled_) return sl::json_fail("no Wi-Fi in this build");
    std::string list;
    for (const auto& l : scan())
        list += (list.empty() ? "" : ",") + sl::Json().add("signal", l.signal).add("freq", l.freq)
                                               .add("security", l.security).add("ssid", l.ssid).str();
    return sl::Json().add("ok", true).raw("networks", "[" + list + "]").str();
}

std::string NetControl::test_json(const std::map<std::string, std::string>& form) {
    auto answer = [](bool ok, const std::string& text) { return sl::Json().add("ok", ok).add("text", text).str(); };
    if (!enabled_) return answer(false, "no Wi-Fi in this build");
    NetworkSettings n = load();
    std::map<std::string, std::string> f = form;
    f.erase("connection");
    std::string err;
    if (!network_apply(n, f, &err)) return answer(false, err);
    if (n.wifi_ssid.empty()) return answer(false, "no network named");
    std::unique_lock<std::mutex> nl(change_mu_, std::try_to_lock);
    if (!nl.owns_lock()) return answer(false, busy());
    Holding h(change_by_, "a Wi-Fi test is running: try again when it has finished (up to two minutes)");
    std::string out = test_run(n);
    bool ok = out.rfind("ok ", 0) == 0;
    sl::log::write(ok ? sl::log::INFO : sl::log::WARN, "wifi", "test of a network: %s", out.empty() ? "no answer" : out.c_str());
    return answer(ok, out.empty() ? "no answer" : out.substr(ok ? 3 : 5));
}

std::string NetControl::settings_json() const {
    NetworkSettings n = load();
    return sl::Json().add("hostname", n.hostname).add("mode", n.address.empty() ? "dhcp" : "static")
        .add("address", n.address).add("gateway", n.gateway).add("dns", n.dns).add("ntp", n.ntp)
        .add("connection", n.connection).add("ipv6", n.ipv6).add("wifi_ssid", n.wifi_ssid).add("wifi_saved", !n.wifi_ssid.empty())
        .add("wifi_open", !n.wifi_ssid.empty() && n.wifi_psk.empty()).add("wifi_wpa3", !n.wifi_pass.empty())
        .add("wifi_country", n.wifi_country).str();
}

long NetControl::pending_s() const {
    if (!enabled_) return 0;
    long end = sl::fs::read_long("/run/link-net.pending", -1);
    return end >= 0 ? std::max(0L, end - sl::net::uptime_s()) : 0;
}

std::vector<std::string> NetControl::host_names() const {
    std::vector<std::string> v{mdns_host_};
    char h[256] = "";
    if (gethostname(h, sizeof h - 1) == 0 && h[0]) v.push_back(h);
    if (enabled_) v.push_back(load().hostname);
    return v;
}

// A phone's network, saved as the page saves one: link-net's trial, confirmed only once the interface in use has an
// address, else taken back at once.  Tested beside the active interface first when it can be (a wrong password then
// costs nothing and says so); with Wi-Fi the interface in use, it cannot (one network at a time on it): the trial
// alone tells.  DHCP: a static address belongs to the old network and could strand the Link
bool NetControl::join(const std::string& ssid, const std::string& pass, std::string* url, std::string* why) {
    std::unique_lock<std::mutex> nl(change_mu_, std::try_to_lock);
    if (!nl.owns_lock()) { *why = busy(); return false; }
    Holding h(change_by_, PHONE_BUSY);
    NetworkSettings n = load();
    std::map<std::string, std::string> f{{"wifi_ssid", ssid}};
    if (pass.empty()) f["wifi_open"] = "on";
    else f["wifi_password"] = pass;
    std::string err;
    if (!network_apply(n, f, &err)) {
        *why = err;
        return false;
    }
    if (n.connection == "ethernet") n.connection = "auto";   // a network sent for Wi-Fi is for Wi-Fi
    n.address.clear();
    n.gateway.clear();
    n.dns.clear();
    if (on_trial()) {
        *why = "a network change is on trial";
        return false;
    }
    if (sl::net::linknet_iface() != "wlan0") {
        std::string out = test_run(n);
        const bool ok = out.rfind("ok ", 0) == 0;
        sl::log::write(ok ? sl::log::INFO : sl::log::WARN, "wifi", "test of the network a phone sent: %s",
                       out.empty() ? "no answer" : out.c_str());
        if (!ok) {
            *why = out.empty() ? "no answer" : out.rfind("fail ", 0) == 0 ? out.substr(5) : out;
            return false;
        }
    }
    const std::string tmp = netconf_ + ".phone";
    if (!conf_write(tmp, network_pairs(n), HEADER, 0600)) {
        *why = "could not write the network settings";
        return false;
    }
    LOGI("network", "trying the Wi-Fi network a phone sent");
    // apply, confirm and revert are short and change the network's state: never cut half way by a stop (a trial
    // marker left without its timer would refuse every later change).  The wait between them may be
    int applied;
    {
        sl::proc::Cancel::Shield whole;
        applied = sl::proc::run({LINK_NET, "apply", tmp});
    }
    if (applied != 0) {
        unlink(tmp.c_str());
        *why = "a network change is on trial";
        return false;
    }
    std::string out = sl::proc::last_line(sl::proc::capture({LINK_NET, "online", "60"}, 75));
    sl::proc::Cancel::Shield whole;   // (the confirm or the revert below: whole, also at a stop)
    sl::log::write(out.rfind("ok ", 0) == 0 ? sl::log::INFO : sl::log::WARN, "network", "the phone's network: %s",
                   out.empty() ? "no answer" : out.c_str());
    if (out.rfind("ok ", 0) != 0 || sl::proc::run({LINK_NET, "confirm"}) != 0) {
        sl::proc::run({LINK_NET, "revert"});
        LOGI("network", "back to the previous settings");
        *why = out.rfind("fail ", 0) == 0 ? out.substr(5) : out.empty() ? "no answer" : "the trial ended before it was confirmed";
        return false;
    }
    // "ok <iface> <ip>": where the settings page is now
    *url = page_url(out.substr(out.rfind(' ') + 1));
    return true;
}

void NetControl::reset() {
    if (enabled_) sl::proc::run({LINK_NET, "reset"}, false);
}

void NetControl::ap(bool on, const std::string& name) {
    if (!enabled_) return;
    // (the name as an argument of the shell, not in its script: nothing in it is ever read as shell)
    if (on) sl::proc::run({"/bin/sh", "-c", std::string(LINK_NET) + " ap start \"$1\" >> /run/link-net.log 2>&1", "sh", name}, false);
    else sl::proc::run({"/bin/sh", "-c", std::string(LINK_NET) + " ap stop >> /run/link-net.log 2>&1"}, false);
}

void NetControl::poll() {
    if (!enabled_) return;
    const std::string was = iface_;
    iface_ = sl::net::linknet_iface();
    if (iface_ != "wlan0") {
        std::lock_guard<std::mutex> l(wifi_mu_);
        wifi_signal_ = 0;
        wifi_security_.clear();
        return;
    }
    const int64_t now = sl::mono_ms();
    if ((was == "wlan0" && now - wifi_read_ms_ < 5000) || reading_.load()) return;
    wifi_read_ms_ = now;
    if (reader_.joinable()) reader_.join();   // (finished: reading_ is false)
    reading_.store(true);
    reader_ = std::thread([this] {
        // link-net status: "iface=", "wpa_state=", "security=", "signal=" lines
        std::string security;
        int signal = 0;
        for (const auto& line : sl::words(sl::proc::capture({LINK_NET, "status"}, 5))) {
            if (line.rfind("security=", 0) == 0) security = line.substr(9);
            else if (line.rfind("signal=", 0) == 0) signal = static_cast<int>(sl::to_long(line.substr(7), 0));
        }
        {
            std::lock_guard<std::mutex> l(wifi_mu_);
            wifi_security_ = security;
            wifi_signal_ = signal;
        }
        reading_.store(false);
    });
}

std::string NetControl::hostname_changed() const {
    if (!enabled_ || on_trial()) return "";
    NetworkSettings n = load();
    return n.hostname != mdns_host_ ? n.hostname : "";
}
