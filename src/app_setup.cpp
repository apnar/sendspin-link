// sendspin-link: setting the Link up from a phone over Bluetooth (improv.h; docs/setup-from-a-phone.md)
#include <arpa/inet.h>
#include <fcntl.h>
#include <unistd.h>

#include <cctype>
#include <atomic>
#include <map>
#include <cstdlib>

#include "app.h"
#include "util/clock.h"
#include "util/fs.h"
#include "util/log.h"
#include "util/netinfo.h"
#include "util/text.h"

#ifndef SENDSPIN_LINK_VERSION
#define SENDSPIN_LINK_VERSION "dev"
#endif

void App::mark_online() {
    const std::string been_online = opt_.state + "/config/been-online";
    if (sl::fs::exists(been_online)) return;
    static std::atomic<bool> told{false};   // (the setup's thread and the main loop)
    int fd = ::open(been_online.c_str(), O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
    if (fd >= 0) {
        ::close(fd);
        LOGI("setup", "on a network: set up from now on (a phone's setup needs the button)");
    } else if (!told.exchange(true)) {
        // (userdata full or read-only: the Link stays open to any phone in an outage; said once)
        LOGW("setup", "could not mark the Link as having been online (%s)", sl::log::err().c_str());
    }
}

bool App::is_set_up() {
    if (api_ && api_->has_key()) return true;
    if (sl::fs::exists(opt_.state + "/config/been-online")) return true;
    std::lock_guard<std::mutex> l(cfg_mu_);
    return !cfg_.web_password.empty();
}

// The setup access point, looked at once a second: offered like the Bluetooth setup (20 s without a network for a
// Link never set up, 10 minutes for one that was: an outage is usually short), stopped a minute after a network is
// back (the phone that joined reads the answer first) or when the setting goes off.  Its name: the player's, and the
// end of the MAC, so two Links nearby differ
void App::ap_tick() {
    if (!ON_DEVICE || !net_.enabled()) return;
    const int64_t now = sl::mono_ms();
    if (now < ap_next_ms_) return;
    ap_next_ms_ = now + 1000;
    // The access point as it really is: link-net runs in the background and can fail (no firmware, no driver), and
    // its wpa_supplicant can end.  Running though not wanted (left by the last start of the player, or a start
    // that finished after a stop): taken over at the first look, stopped after that; wanted but not running a
    // minute and a half after the start: given up, tried again in 5 minutes
    const bool running = ap_running();
    if (!ap_adopted_) {
        ap_adopted_ = true;
        if (running) {
            ap_on_ = true;
            ap_flag_.store(true);
            ap_started_ms_ = now;
            ap_name_ = "(running)";
        }
    } else if (running && !ap_on_ && now - ap_stop_sent_ms_ > 30000) {
        ap_stop_sent_ms_ = now;
        net_.ap(false);
        LOGW("setup", "the setup access point ran without being wanted: stopped");
    } else if (!running && ap_on_ && now - ap_started_ms_ > 90000) {
        ap_on_ = false;
        ap_flag_.store(false);
        ap_retry_ms_ = now + 300000;
        LOGW("setup", "the setup access point did not start or ended (/run/link-net.log): tried again in 5 minutes");
    }
    bool allowed;
    std::string name;
    {
        std::lock_guard<std::mutex> l(cfg_mu_);
        allowed = cfg_.setup_ap;
        name = cfg_.name;
    }
    // (tests: /run/sendspin-link.improv-offline makes the Link look offline to the setup, and the access point comes
    // after 20 s whatever the Link's state)
    const bool test_offline = sl::fs::exists("/run/sendspin-link.improv-offline");
    const bool online = !test_offline && sl::net::lan_online();
    if (online) {
        ap_offline_since_ms_ = -1;
        if (ap_online_since_ms_ < 0) ap_online_since_ms_ = now;
        mark_online();
    } else {
        ap_online_since_ms_ = -1;
        if (ap_offline_since_ms_ < 0) ap_offline_since_ms_ = now;
    }
    if (!ap_on_) {
        const int64_t wait = is_set_up() && !test_offline ? 600000 : 20000;
        if (!allowed || online || now - ap_offline_since_ms_ < wait || now < ap_retry_ms_ || net_.pending_s() > 0 ||
            sl::net::uptime_s() < 30)
            return;
        std::string clean;
        for (char c : name)
            if (std::isalnum(static_cast<unsigned char>(c)) || c == ' ' || c == '-') clean += c;
        if (clean.size() > 20) clean.resize(20);
        if (clean.empty()) clean = hw_->caps().model;
        std::string mac = sl::net::device_mac();   // "AA:BB:CC:DD:EE:FF"
        std::string tail;
        for (size_t i = mac.size() >= 5 ? mac.size() - 5 : 0; i < mac.size(); i++)
            if (mac[i] != ':') tail += static_cast<char>(std::tolower(static_cast<unsigned char>(mac[i])));
        ap_name_ = clean + " Setup " + tail;
        net_.ap(true, ap_name_);
        ap_on_ = true;
        ap_flag_.store(true);
        ap_started_ms_ = now;
        LOGI("setup", "no network: the setup access point \"%s\" (its page at http://%s/)", ap_name_.c_str(), sl::net::SETUP_AP_ADDR);
        return;
    }
    // a minute after a network is back (the phone that joined reads the answer first); at once when that network
    // is in the access point's own 10.94.173.0/28 (two routes to it), or the setting went off
    const bool clash = online && sl::net::lan_overlaps_setup_ap();
    if (!allowed || clash || (online && now - ap_online_since_ms_ >= 60000 && !ap_joining_.load())) {
        net_.ap(false);
        ap_stop_sent_ms_ = now;
        ap_on_ = false;
        ap_flag_.store(false);
        LOGI("setup", "the setup access point stopped (%s)",
             !allowed ? "the setting is off" : clash ? "the network uses its addresses" : "on a network");
    }
}

bool App::ap_running() {
    const long pid = sl::fs::read_long("/run/wpa_ap.pid", -1);
    if (pid <= 0) return false;
    std::string cmd;
    sl::fs::read_all("/proc/" + std::to_string(pid) + "/cmdline", &cmd, 4096);
    return cmd.rfind("wpa_supplicant", 0) == 0 || cmd.find("/wpa_supplicant") != std::string::npos;
}

// The access point's join form: the network tested where it can be, tried and confirmed once it has an address
// (NetControl::join, as for the Bluetooth setup), on press_worker_: it takes up to two minutes.  The access point is
// open to anyone in range, and its page needs no password: a set-up Link takes a join only with the action button,
// page password or not.  A press stays good for 10 minutes of tries (a mistyped password needs no second press),
// as the Bluetooth setup's does
std::string App::setup_join(const std::map<std::string, std::string>& form) {
    if (!ap_flag_.load()) return sl::json_fail("the setup access point is not on");
    auto get = [&form](const char* k) { auto it = form.find(k); return it == form.end() ? std::string() : it->second; };
    const std::string ssid = get("wifi_ssid"), pass = get("wifi_password");
    if (ssid.empty() || ssid.size() > 32) return sl::json_fail("wifi_ssid: 1 to 32 characters");
    if (!pass.empty() && (pass.size() < 8 || pass.size() > 63)) return sl::json_fail("wifi_password: 8 to 63 characters, or none");
    auto run = [this, ssid, pass] {
        ap_authorized_until_ms_.store(sl::mono_ms() + 600000);
        ap_joining_.store(true);
        std::string url, why;
        const bool ok = net_.join(ssid, pass, &url, &why);
        ap_joining_.store(false);
        if (!ok) return sl::json_fail(why.empty() ? "it did not join" : why);
        return sl::Json().add("ok", true).add("url", url).str();
    };
    const std::string what = "join the Wi-Fi network \"" + ssid + "\"";
    if (is_set_up() && sl::mono_ms() >= ap_authorized_until_ms_.load()) return with_press(what, run, {}, true);
    return start_job(what, run);
}

void App::start_setup() {
    if (!net_.enabled()) return;
    ImprovHooks ih;
    ih.enabled = [this] {
        std::lock_guard<std::mutex> l(cfg_mu_);
        return cfg_.improv;
    };
    // (tests: /run/sendspin-link.improv-offline makes the Link look offline to the setup alone)
    // set up: Home Assistant adopted the Link, the settings page has a password, or the Link has been on a network
    // (it is somebody's, and its music may need nothing else).  Only a Link that never had one is open to any phone;
    // a set-up Link takes a new network only with the action button.  The mark is kept on userdata: the 10 s hold,
    // which clears the password, does not reopen it
    ih.online = [this] {
        if (sl::fs::exists("/run/sendspin-link.improv-offline") || !sl::net::lan_online()) return false;
        mark_online();
        return true;
    };
    ih.set_up = [this] { return is_set_up(); };
    {
        std::lock_guard<std::mutex> l(cfg_mu_);
        ih.name = cfg_.name;
    }
    ih.version = SENDSPIN_LINK_VERSION;
    ih.model = hw_->caps().model;
    ih.scan = [this](std::vector<WifiNet>* nets) {
        for (const auto& l : net_.scan()) nets->push_back({l.ssid, l.signal, l.security != "open"});
        return true;
    };
    ih.join = [this](const std::string& ssid, const std::string& pass, std::string* url, std::string* why) {
        return net_.join(ssid, pass, url, why);
    };
    improv_ = std::make_unique<Improv>(ih);
    if (!radio_) radio_ = std::make_unique<BtRadio>();
    ble_ = std::make_unique<BlePeripheral>(improv_->gatt(), *radio_);
    Improv* improv = improv_.get();
    ble_->on_connection = [improv](bool up) { improv->on_connection(up); };
    ble_->on_heard = [improv] { improv->on_heard(); };
    if (const char* t = getenv("SL_IMPROV_TIMES")) improv_->set_times(t);   // NOLINT(concurrency-mt-unsafe): at start
    radio_->off_if_left_on();
    improv_->start(ble_.get());
}
