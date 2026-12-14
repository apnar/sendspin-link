// sendspin-link: the settings page's handlers (web_ui.h; docs/settings.md, API)
#include <sys/utsname.h>
#include <unistd.h>

#include <cmath>

#include "app.h"
#include "system_info.h"
#include "util/clock.h"
#include "util/fs.h"
#include "util/log.h"
#include "util/netinfo.h"
#include "util/proc.h"
#include "util/text.h"

#ifndef SENDSPIN_LINK_VERSION
#define SENDSPIN_LINK_VERSION "dev"
#endif

void App::start_web() {
    if (!opt_.web_port) return;
    WebUi::Handlers wh;
    wh.password = [this] {
        std::lock_guard<std::mutex> l(cfg_mu_);
        return cfg_.web_password;
    };
    // The names the page may be opened by: the announced one, and during a trial the one on trial
    wh.host_names = [this] { return net_.host_names(); };
    wh.status_json = [this] { return status_json(); };
    wh.settings_json = [this] { return settings_json(); };
    wh.log_text = [this] {
        const std::string log = opt_.state + "/log";
        return sl::fs::exists(log) ? sl::fs::read_tail(log, 65536) : "(no log at " + log + ")\n";
    };
    wh.save_settings = [this](const std::map<std::string, std::string>& form) {
        bool restart = false;
        std::string err;
        {
            std::lock_guard<std::mutex> l(cfg_mu_);
            err = change_settings(form, &restart);
        }
        if (!err.empty()) return sl::json_fail(err);
        if (api_) api_->publish_all();     // Home Assistant follows the page (outside cfg_mu_: its states take it)
        return sl::Json().add("ok", true).add("restart", restart).str();
    };
    wh.forget_ha = [this]() -> std::string {
        if (!api_) return sl::json_ok(false);
        bool ok = api_->forget_key();
        LOGI("esphome", "key forgotten from the settings page");
        return sl::json_ok(ok);
    };
    wh.save_network = [this](const std::map<std::string, std::string>& form) { return net_.save(form); };
    wh.confirm_network = [this] { return net_.confirm(); };
    wh.restart = [this] {
        restart_at_.store(sl::mono_ms() + 300);
        return sl::json_ok(true);
    };
    // Wi-Fi: networks in range, and a test join beside the active interface (link-net does both)
    wh.wifi_scan = [this] { return net_.scan_json(); };
    wh.wifi_test = [this](const std::map<std::string, std::string>& form) { return net_.test_json(form); };
    wh.reboot = [this]() -> std::string {
        if (!net_.enabled()) return sl::json_ok(false);
        LOGI("reboot", "asked from the settings page");
        sl::proc::run({"/sbin/reboot"}, false);
        return sl::json_ok(true);
    };
    web_ = std::make_unique<WebUi>(static_cast<uint16_t>(opt_.web_port), wh);
    if (!web_->start()) web_.reset();
}

std::string App::status_json() {
    Status st;
    std::string nm;
    {
        std::lock_guard<std::mutex> l(cfg_mu_);
        st = status_;
        nm = cfg_.name;
    }
    char fmt[48] = "";
    if (st.rate) std::snprintf(fmt, sizeof fmt, "%.1f kHz · %u-bit", st.rate / 1000.0, st.bits);
    sl::Json j;
    j.add("version", SENDSPIN_LINK_VERSION).add("name", nm).add("hostname", opt_.mdns_host)
        .add("improv", improv_ ? improv_->status() : "off").add("ip", sl::net::lan_ipv4_str())
        .add("uptime", sl::net::uptime_s()).add("connected", st.connected).add("synced", st.synced)
        .add("playing", st.playing).add("format", fmt).add("volume", st.volume).add("muted", st.muted)
        .add("input", st.input).add("signal", st.signal).add("streaming", st.streaming).add("level", st.level, 1)
        .add("headphones", st.headphones).add("delay_ms", st.delay_ms).add("net_pending", net_.pending_s())
        .add("iface", st.iface).add("underruns", st.underruns).add("out_stalls", st.out_stalls)
        .add("overruns", st.overruns).add("in_stalls", st.in_stalls);
    clock_.json(j);
    if (std::string sys = ON_LINK ? system_json() : ""; !sys.empty()) j.raw("system", sys);   // (the Link's, not a PC's)
    if (!std::isnan(st.soc_temp)) j.add("soc_temp", st.soc_temp, 1);
    if (st.iface == "wlan0")
        j.add("wifi_ssid", net_.load().wifi_ssid).add("wifi_signal", st.wifi_signal).add("wifi_security", st.wifi_security);
    j.add("ha_api", api_ != nullptr);
    if (api_) j.add("ha_key", api_->has_key()).add("ha_clients", api_->connected()).add("ha_node", node_);
    return j.str();
}

std::string App::settings_json() {
    sl::Json set;
    {
        std::lock_guard<std::mutex> l(cfg_mu_);
        for (const auto& [k, v] : settings_pairs(cfg_))
            if (k != "web_password") set.add(k.c_str(), v);    // (never sent back)
        set.add("password_set", !cfg_.web_password.empty());
    }
    sl::Json j;
    j.raw("settings", set.str());
    if (net_.enabled()) j.raw("network", net_.settings_json());
    // a reboot comes back into Linux where the kernel has kexec and link-down can use it (mainline kernel)
    bool reboot_returns = access("/sys/kernel/kexec_loaded", F_OK) == 0 && access("/data/sendspin-linux/mainline/kexec", X_OK) == 0;
    struct utsname un {};
    uname(&un);
    j.raw("caps", sl::Json().add("hw", ON_LINK).add("network", net_.enabled()).add("reboot_returns", reboot_returns)
                      .add("kernel", un.release).str());
    return j.str();
}
