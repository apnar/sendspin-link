// sendspin-link: the settings page's handlers (web_ui.h; docs/settings.md, API)
#include <sys/utsname.h>
#include <unistd.h>

#include <cmath>
#include <ctime>

#include "app.h"
#include "backup.h"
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
    // Forgetting the key lets any Home Assistant adopt the Link: with a page password, the password vouches for it;
    // without one, a press of the action button within 30 s does (where the Link has the button)
    wh.forget_ha = [this]() -> std::string {
        if (!api_) return sl::json_ok(false);
        bool has_password;
        {
            std::lock_guard<std::mutex> l(cfg_mu_);
            has_password = !cfg_.web_password.empty();
        }
        if (ON_LINK && !has_password) {
            forget_armed_until_.store(sl::mono_ms() + 30000);
            LOGI("esphome", "forgetting the key asked for: waiting 30 s for a press of the action button");
            return sl::Json().add("ok", true).add("press", true).add("within", 30).str();
        }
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
    wh.backup = [this](bool secrets) { return backup_file(secrets); };
    // A factory reset (the Link's run script does it at the next start: sendspin-link-run)
    if (ON_LINK && net_.enabled())
        wh.factory_reset = [this](const std::map<std::string, std::string>& form) {
            auto it = form.find("confirm");
            if (it == form.end() || it->second != "erase") return sl::json_fail("confirm=erase is needed");
            if (!sl::fs::write_atomic(opt_.state + "/factory-reset", "", 0600)) return sl::json_fail("could not mark it");
            LOGW("main", "factory reset asked for on the settings page: restarting into it");
            restart_at_.store(sl::mono_ms() + 800);
            return sl::Json().add("ok", true).add("url", "http://" + node_ + ".local/").str();
        };
    wh.restore = [this](const std::map<std::string, std::string>& form) { return restore_backup(form); };
    // Updates of the player itself, where link-update is installed (the Link's root)
    updater_ = std::make_unique<Updater>(ON_LINK && sl::fs::exists("/usr/local/bin/link-update"), SENDSPIN_LINK_VERSION);
    if (updater_->enabled()) {
        Updater* u = updater_.get();
        auto restarting = [this](bool r, std::string j) {
            if (r) restart_at_.store(sl::mono_ms() + 800);   // after the answer has gone out
            return j;
        };
        wh.update_check = [u] { return u->check_json(); };
        wh.update_install = [u, restarting] { bool r = false; std::string j = u->install_json(&r); return restarting(r, j); };
        wh.update_rollback = [u, restarting] { bool r = false; std::string j = u->rollback_json(&r); return restarting(r, j); };
        wh.update_stage = [u, restarting](const std::string& f) { bool r = false; std::string j = u->stage_json(f, &r); return restarting(r, j); };
        wh.update_upload_path = u->upload_path();
    }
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
        .add("headphones", st.headphones).add("no_pcm", st.no_pcm).add("delay_ms", st.delay_ms).add("net_pending", net_.pending_s())
        .add("iface", st.iface).add("underruns", st.underruns).add("out_stalls", st.out_stalls)
        .add("overruns", st.overruns).add("in_stalls", st.in_stalls);
    clock_.json(j);
    if (std::string sys = ON_LINK ? system_json() : ""; !sys.empty()) j.raw("system", sys);   // (the Link's, not a PC's)
    if (!std::isnan(st.soc_temp)) j.add("soc_temp", st.soc_temp, 1);
    if (st.iface == "wlan0")
        j.add("wifi_ssid", net_.load().wifi_ssid).add("wifi_signal", st.wifi_signal).add("wifi_security", st.wifi_security);
    if (announce_)
        if (std::string c = announce_->conflict(); !c.empty()) j.add("mdns_conflict", c);   // two devices named alike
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
                      .add("kernel", un.release).add("update", updater_ && updater_->enabled())
                      .add("factory_reset", ON_LINK && net_.enabled())
                      .add("version", SENDSPIN_LINK_VERSION).str());
    if (updater_ && updater_->enabled()) j.raw("update", updater_->status_json());
    return j.str();
}

// The settings as a file (backup.h).  The passwords go in only when asked for and the page has a password: whoever
// fetched it then gave that password, and could read and change everything already
std::string App::backup_file(bool secrets) {
    char date[32] = "";
    {
        std::lock_guard<std::mutex> z(sl::log::zone_mutex());
        time_t now = time(nullptr);
        struct tm tm {};
        if (localtime_r(&now, &tm)) strftime(date, sizeof date, "%Y-%m-%d %H:%M", &tm);
    }
    NetworkSettings n;
    if (net_.enabled()) n = net_.load();
    std::lock_guard<std::mutex> l(cfg_mu_);
    const bool with = secrets && !cfg_.web_password.empty();
    return backup_text(cfg_, net_.enabled() ? &n : nullptr, with, SENDSPIN_LINK_VERSION, date);
}

// A backup back: its [settings] as if saved on the page, its [network] only with network=on (on trial, like the
// page's network form).  Nothing is applied when the file does not parse or a setting in it is refused
std::string App::restore_backup(const std::map<std::string, std::string>& form) {
    auto it = form.find("backup");
    if (it == form.end() || it->second.empty()) return sl::json_fail("no backup file");
    std::map<std::string, std::string> set, net;
    std::string err;
    if (!backup_parse(it->second, &set, &net, &err)) return sl::json_fail(err);
    // a backup from a newer version may hold settings this one does not have: left out, and said so
    std::string skipped;
    for (auto i = set.begin(); i != set.end();) {
        if (setting_def(i->first)) { ++i; continue; }
        skipped += (skipped.empty() ? "" : ", ") + i->first;
        i = set.erase(i);
    }
    // the settings first, checked as a whole before anything changes (change_settings applies all or none)
    bool restart = false;
    if (!set.empty()) {
        std::lock_guard<std::mutex> l(cfg_mu_);
        err = change_settings(set, &restart);
    }
    if (!err.empty()) return sl::json_fail(err);
    if (api_) api_->publish_all();
    LOGI("settings", "restored from a backup (%zu settings)", set.size());
    sl::Json j;
    j.add("ok", true).add("restart", restart);
    if (!skipped.empty()) j.add("skipped", skipped);
    auto want = form.find("network");
    if (want != form.end() && want->second == "on" && !net.empty() && net_.enabled()) {
        std::string note;
        auto nf = backup_network_form(net, net_.load().wifi_ssid, &note);
        j.raw("network", net_.save(nf));
        if (!note.empty()) j.add("note", note);
    }
    return j.str();
}
