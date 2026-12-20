// sendspin-link: the settings page's handlers (web_ui.h; docs/settings.md, API)
#include <sys/stat.h>
#include <sys/utsname.h>
#include <unistd.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

#include "app.h"
#include "backup.h"
#include "ssh_keys.h"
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

namespace {
// A restart for an update or a factory reset waits this long, so the page (it asks every 0.7 s while it waits for
// the button) has the answer first
constexpr int64_t RESTART_AFTER_MS = 2500;
constexpr int64_t PRESS_WAIT_MS = 30000;
constexpr int64_t PRESS_LIMIT_SPAN_MS = 10 * 60 * 1000;
constexpr size_t PRESS_LIMIT = 3;
}  // namespace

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
    wh.settings_json = [this](bool on_ap) { return settings_json(on_ap); };
    wh.log_text = [this] {
        const std::string log = opt_.state + "/log";
        return sl::fs::exists(log) ? sl::fs::read_tail(log, 65536) : "(no log at " + log + ")\n";
    };
    wh.save_settings = [this](const std::map<std::string, std::string>& form) {
        auto save = [this, form](bool pressed) {
            bool restart = false;
            std::string err;
            {
                std::lock_guard<std::mutex> l(cfg_mu_);
                err = change_settings(form, &restart, pressed);
            }
            if (!err.empty()) return sl::json_fail(err);
            if (api_) api_->publish_all();     // Home Assistant follows the page (outside cfg_mu_: its states take it)
            return sl::Json().add("ok", true).add("restart", restart).str();
        };
        // The first password waits for the button: once set it vouches for everything the button guards (updates, a
        // factory reset, forgetting Home Assistant's key, the backup's secrets), so whoever sets it must be at the
        // Link.  Changing or removing a password needs the password itself.  Where updates come from and whether
        // their signatures are checked decide what Install may put on the Link: without a password, a change of them
        // waits for the button too
        // (a dry run first: a value that would be refused is said at once, not after a press)
        auto pw = form.find("web_password");
        bool first = false, source = false;
        {
            std::lock_guard<std::mutex> l(cfg_mu_);
            std::string err;
            source = !guarded_changes(form, &err).empty() && cfg_.web_password.empty();
            if (!err.empty()) return sl::json_fail(err);
            if (pw != form.end() && !pw->second.empty()) first = cfg_.web_password.empty();
        }
        auto pressed = [save] { return save(true); };
        if (first && gates_) return with_press("give the settings page a password", pressed);
        if (source && gates_) return with_press("change where updates come from, or how they are checked", pressed);
        return save(false);
    };
    // Forgetting the key lets any Home Assistant adopt the Link: with a page password, the password vouches for it;
    // without one, a press of the action button does (with_press)
    wh.forget_ha = [this]() -> std::string {
        if (!api_) return sl::json_ok(false);
        return with_press("forget Home Assistant's key", [this] {
            bool ok = api_ && api_->forget_key();
            LOGI("esphome", "key forgotten from the settings page: %s", ok ? "done" : "failed");
            return sl::json_ok(ok);
        });
    };
    // Volume, mute and playback from the page: queued for the main loop, which does it as the knob and button do
    wh.control = [this](const std::map<std::string, std::string>& form) -> std::string {
        auto it = form.find("action");
        if (it == form.end()) return sl::json_fail("action= is needed");
        const std::string& a = it->second;
        int v = 0;
        if (a == "volume") {
            auto vi = form.find("volume");
            long n = vi == form.end() ? -1 : sl::to_long(vi->second, -1);
            if (n < 0 || n > 100) return sl::json_fail("volume: 0 to 100");
            v = static_cast<int>(n);
        } else if (a != "mute" && a != "unmute" && a != "play" && a != "pause" && a != "next" && a != "previous") {
            return sl::json_fail("action: volume, mute, unmute, play, pause, next or previous");
        }
        std::lock_guard<std::mutex> l(control_mu_);
        if (control_asked_.size() < 16) control_asked_.emplace_back(a, v);
        return sl::json_ok(true);
    };
    if (ON_DEVICE) wh.test_tone = [this] { return test_tone(); };
    if (bt_) wh.bluetooth = [this](const std::map<std::string, std::string>& form) { return bluetooth_action(form); };
    wh.save_network = [this](const std::map<std::string, std::string>& form) { return net_.save(form); };
    wh.confirm_network = [this] { return net_.confirm(); };
    wh.restart = [this] {
        restart_for("restarted from the settings page", 300);
        return sl::json_ok(true);
    };
    // Wi-Fi: networks in range, and a test join beside the active interface (link-net does both)
    wh.wifi_scan = [this] { return net_.scan_json(); };
    wh.wifi_test = [this](const std::map<std::string, std::string>& form) { return net_.test_json(form); };
    wh.setup_join = [this](const std::map<std::string, std::string>& form) { return setup_join(form); };
    wh.backup = [this](bool secrets) { return backup_file(secrets); };
    wh.diagnostics = [this] { return diagnostics(); };
    // A factory reset (the Link's run script does it at the next start: sendspin-link-run)
    if (ON_DEVICE && net_.enabled())
        wh.factory_reset = [this](const std::map<std::string, std::string>& form) {
            auto it = form.find("confirm");
            if (it == form.end() || it->second != "erase") return sl::json_fail("confirm=erase is needed");
            // ssh=remove: the SSH keys go too (the marker says so to the run script); anything else keeps them
            auto s = form.find("ssh");
            const bool ssh = s != form.end() && s->second == "remove";
            return with_press(ssh ? "reset the Link to its factory settings, SSH keys too" : "reset the Link to its factory settings",
                              [this, ssh] {
                if (!sl::fs::write_atomic(opt_.state + "/factory-reset", ssh ? "ssh\n" : "", 0600))
                    return sl::json_fail("could not mark it");
                LOGW("main", "factory reset asked for on the settings page%s: restarting into it", ssh ? ", SSH keys too" : "");
                restart_for("a factory reset", RESTART_AFTER_MS);
                return sl::Json().add("ok", true).add("url", "http://" + node_ + ".local/").str();
            });
        };
    wh.restore = [this](const std::map<std::string, std::string>& form) { return restore_backup(form); };
    // The SSH keys that may log in as root: a change is a hand-over (root on the Link), so it waits for the password
    // or the button, like an update
    wh.ssh_keys = [this](const std::map<std::string, std::string>& form) {
        auto get = [&form](const char* k) { auto it = form.find(k); return it == form.end() ? std::string() : it->second; };
        const std::string action = get("action");
        if (action != "add" && action != "remove") return sl::json_fail("action=add or action=remove");
        const std::string key = get("key"), id = get("id");
        const long index = sl::to_long(get("index"), -1);
        if (action == "remove" && (index < 0 || id.empty())) return sl::json_fail("index=<n> and id=<the key> are needed");
        // the file as it is, refused when larger than the page edits (a hand-written one: edited by hand)
        auto read_keys = [this](std::string* text) {
            const std::string file = ssh_keys_file();
            struct stat st {};
            if (::stat(file.c_str(), &st) == 0 && static_cast<size_t>(st.st_size) > sl::ssh::MAX_FILE)
                return std::string("the key file is larger than the page edits: edit it over SSH");
            text->clear();
            sl::fs::read_all(file, text, sl::ssh::MAX_FILE + 1);
            return std::string();
        };
        auto change = [&](const std::string& text, std::string* out) {
            return action == "add" ? sl::ssh::add(text, key, out) : sl::ssh::remove(text, static_cast<size_t>(index), id, out);
        };
        // checked before the wait, so a bad key is said at once
        std::string text, out;
        std::string why = read_keys(&text);
        if (why.empty()) why = change(text, &out);
        if (!why.empty()) return sl::json_fail(why);
        return with_press(action == "add" ? "add an SSH key" : "remove an SSH key", [this, action, key, id, index, read_keys] {
            // again under the press: the file may have changed while the button was awaited
            std::string now, next;
            std::string why2 = read_keys(&now);
            if (why2.empty())
                why2 = action == "add" ? sl::ssh::add(now, key, &next) : sl::ssh::remove(now, static_cast<size_t>(index), id, &next);
            if (!why2.empty()) return sl::json_fail(why2);
            const std::string file = ssh_keys_file();
            ::mkdir(file.substr(0, file.rfind('/')).c_str(), 0700);
            if (!sl::fs::write_atomic(file, next, 0600)) return sl::json_fail("could not write the keys");
            LOGI("ssh", "an SSH key %s from the settings page", action == "add" ? "added" : "removed");
            return sl::json_ok(true);
        });
    };
    // Updates of the player itself, where link-update is installed (the Link's root)
    updater_ = std::make_unique<Updater>(ON_DEVICE && sl::fs::exists("/usr/local/bin/link-update"), SENDSPIN_LINK_VERSION);
    // a player put in place by hand onto an older root: said in the log (the page's Updates show it too)
    if (ON_DEVICE) {
        const long have = sl::fs::read_long(ROOT_LEVEL_FILE, 0);
        if (have < ROOT_NEEDED)
            LOGW("update", "this player needs Linux root level %d, this root is level %ld: update the root (docs/install.md)",
                 ROOT_NEEDED, have);
    }
    if (updater_->enabled()) {
        Updater* u = updater_.get();
        auto restarting = [this](bool r, std::string j) {
            if (r) reboot_for("an update: into the other slot", RESTART_AFTER_MS);   // after the page has had the answer
            return j;
        };
        wh.update_check = [this, u] { return u->check_json(update_source()); };
        wh.update_install = [this, u, restarting](const std::map<std::string, std::string>& form) {
            auto t = form.find("tag");
            const std::string tag = t == form.end() ? std::string() : t->second;
            return with_press("install the latest release", [this, u, restarting, tag] {
                bool r = false;
                std::string j = u->install_json(update_source(), tag, &r);
                return restarting(r, j);
            });
        };
        wh.update_rollback = [this, u, restarting] {
            return with_press("go back to the previous version", [u, restarting] {
                bool r = false;
                std::string j = u->rollback_json(&r);
                return restarting(r, j);
            });
        };
        // the upload waits under its own name, so another upload cannot take its place while the button is awaited
        wh.update_stage = [this, u, restarting](const std::string& f) {
            const std::string waiting = f + ".waiting";
            if (::rename(f.c_str(), waiting.c_str()) != 0) return sl::json_fail("could not keep the upload");
            return with_press(
                "install the uploaded file",
                [u, restarting, waiting] {
                    bool r = false;
                    std::string j = u->stage_json(waiting, &r);
                    return restarting(r, j);
                },
                [waiting] { ::unlink(waiting.c_str()); });
        };
        wh.update_upload_path = u->upload_path();
    }
    // (tests: a PC build under SL_TEST_GATES has stand-ins for the Link's guarded actions, which do nothing but
    // answer, so the route tests see their gate: a press without a password, a job with one)
    if (!ON_DEVICE && gates_) {
        auto stand_in = [](const char* what) { return sl::Json().add("ok", true).add("stand_in", what).str(); };
        wh.update_rollback = [this, stand_in] { return with_press("go back (a test stand-in)", [stand_in] { return stand_in("rollback"); }); };
        wh.factory_reset = [this, stand_in](const std::map<std::string, std::string>& form) {
            auto it = form.find("confirm");
            if (it == form.end() || it->second != "erase") return sl::json_fail("confirm=erase is needed");
            return with_press("a factory reset (a test stand-in)", [stand_in] { return stand_in("factory-reset"); });
        };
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
        .add("peak", st.peak, 1).add("clipping", st.clipping).add("clips", st.clips)
        .add("headphones", st.headphones).add("no_pcm", st.no_pcm).add("delay_ms", st.delay_ms).add("net_pending", net_.pending_s())
        .add("iface", st.iface).add("underruns", st.underruns).add("out_stalls", st.out_stalls)
        .add("overruns", st.overruns).add("in_stalls", st.in_stalls).add("last_restart", start_reason_)
        .add("setup_ap", ap_flag_.load());
    {   // the IPv6 addresses of the interface in use (none with IPv6 off)
        std::string list;
        for (const auto& a6 : sl::net::ipv6_addrs(st.iface)) list += (list.empty() ? "" : ",") + sl::json_str(sl::net::ipv6_str(a6));
        j.raw("ip6", "[" + list + "]");
    }
    clock_.json(j);
    if (std::string sys = ON_DEVICE ? system_json() : ""; !sys.empty()) j.raw("system", sys);   // (the Link's, not a PC's)
    if (!std::isnan(st.soc_temp)) j.add("soc_temp", st.soc_temp, 1);
    if (st.iface == "wlan0")
        j.add("wifi_ssid", net_.load().wifi_ssid).add("wifi_signal", st.wifi_signal).add("wifi_security", st.wifi_security);
    if (announce_)
        if (std::string c = announce_->conflict(); !c.empty()) j.add("mdns_conflict", c);   // two devices named alike
    press_status(j);
    {
        std::lock_guard<std::mutex> l(client_events_.mu);
        sl::Json p;
        p.add("paired", client_->is_paired()).add("window", client_events_.window_wanted());
        if (!client_events_.code.empty()) p.add("code", client_events_.code);
        if (!client_events_.last.empty()) p.add("last", client_events_.last);
        j.raw("pairing", p.str());
    }
    j.add("ha_api", api_ != nullptr);
    if (api_) j.add("ha_key", api_->has_key()).add("ha_clients", api_->connected()).add("ha_node", node_);
    if (bt_) {
        const BtAudio::Status b = bt_->status();
        std::string paired;
        for (const auto& d : b.paired)
            paired += (paired.empty() ? "" : ",") + sl::Json().add("addr", d.addr).add("name", d.name).str();
        j.raw("bluetooth", sl::Json().add("on", b.on).add("state", b.state).add("device", b.device).add("codec", b.codec)
                               .add("pairing_left", b.pairing_left).add("underruns", b.underruns)
                               .raw("paired", "[" + paired + "]").str());
    }
    return j.str();
}

void App::write_update_key() {
    const std::string file = opt_.state + "/config/update-key.pub";
    if (cfg_.update_key.empty()) {
        ::unlink(file.c_str());
        return;
    }
    if (!sl::fs::write_atomic(file, "untrusted comment: the settings page's update key\n" + cfg_.update_key + "\n", 0600))
        LOGW("update", "could not write %s", file.c_str());
}

Updater::Source App::update_source() {
    Updater::Source src;
    std::lock_guard<std::mutex> l(cfg_mu_);
    if (!cfg_.update_repo.empty()) src.repo = cfg_.update_repo;
    src.verify = cfg_.update_verify;
    if (!cfg_.update_key.empty()) {
        // the file written when the setting was saved: as it says, or no update at all (never the project's keys in
        // place of the owner's)
        const std::string file = opt_.state + "/config/update-key.pub";
        std::string have;
        if (!sl::fs::read_all(file, &have, 4096) || have.find("\n" + cfg_.update_key + "\n") == std::string::npos)
            write_update_key();
        if (!sl::fs::read_all(file, &have, 4096) || have.find("\n" + cfg_.update_key + "\n") == std::string::npos)
            src.error = "the update key could not be written to " + file;
        src.key_file = file;
    }
    return src;
}

std::string App::settings_json(bool on_ap) {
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
    struct utsname un {};
    uname(&un);
    // the board's (board.h): hw its own hardware; absent the settings it has no hardware for (the page hides them)
    const BoardCaps& bc = hw_->caps();
    std::string absent;
    if (bc.hardware)
        for (const auto& d : settings_schema())
            if (!board_offers(bc, d)) absent += (absent.empty() ? "" : ",") + sl::json_str(d.key);
    j.raw("caps", sl::Json().add("hw", bc.hardware).add("network", net_.enabled())
                      .add("board", bc.id).add("model", bc.model).add("inputs", bc.inputs)
                      .add("headphones", bc.headphones).add("ethernet", bc.ethernet)
                      .raw("absent", "[" + absent + "]")
                      .add("kernel", un.release).add("update", updater_ && updater_->enabled())
                      .add("factory_reset", ON_DEVICE && net_.enabled()).add("ssh", ON_DEVICE)
                      .add("version", SENDSPIN_LINK_VERSION).str());
    if (updater_ && updater_->enabled()) j.raw("update", updater_->status_json());
    // the SSH keys, but not to the open setup network (their comments name people and computers)
    if (!on_ap) {
        std::string keys;
        sl::fs::read_all(ssh_keys_file(), &keys, sl::ssh::MAX_FILE);
        j.raw("ssh_keys", sl::ssh::list_json(keys));
    }
    // the pairing token (it lets a server pair without Home Assistant): only while the page has a password, whoever
    // reads this gave it
    {
        std::lock_guard<std::mutex> l(cfg_mu_);
        if (!cfg_.web_password.empty() && !pairing_token_.empty()) j.add("pairing_token", pairing_token_);
    }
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
    return backup_text(cfg_, net_.enabled() ? &n : nullptr, with, SENDSPIN_LINK_VERSION, date, node_);
}

// Everything a bug report needs in one file, nothing secret: the version and status, the settings without passwords,
// the update and network state, the kernel's last messages and the player's log
std::string App::diagnostics() {
    // the last lines of a text (all of it when it has fewer; "" for "")
    auto tail = [](const std::string& text, size_t lines) -> std::string {
        size_t at = text.size(), n = 0;
        while (at > 0 && n <= lines) {
            at = text.rfind('\n', at - 1);
            if (at == std::string::npos) return text;
            n++;
        }
        return at < text.size() ? text.substr(at + 1) : text;
    };
    std::string out = "# sendspin-link diagnostics: " + std::string(SENDSPIN_LINK_VERSION) + ", unit " + node_ + "\n";
    struct utsname un {};
    uname(&un);
    out += "kernel " + std::string(un.release) + " " + un.version + "\n";
    // (the status without a pairing code shown at the moment: a file for a bug report is not the device's display)
    std::string st = status_json();
    if (size_t c = st.find("\"code\":\""); c != std::string::npos)
        if (size_t e = st.find('"', c + 8); e != std::string::npos) st.replace(c + 8, e - c - 8, "(hidden)");
    out += "\n== status\n" + st + "\n";
    out += "\n== settings (no passwords)\n" + backup_file(false);
    if (updater_ && updater_->enabled()) {
        out += "\n== updates\n" + sl::proc::capture({"/usr/local/bin/link-update", "status"}, 10);
        std::string ul;
        if (sl::fs::read_all("/data/sendspin-link/system/update/log", &ul, 1 << 20)) out += tail(ul, 20);
    }
    if (ON_DEVICE) {
        std::string nl;
        if (sl::fs::read_all("/run/link-net.log", &nl, 1 << 20)) out += "\n== network (link-net)\n" + tail(nl, 40);
        out += "\n== kernel log (the last 150 lines)\n" + tail(sl::proc::capture({"/bin/dmesg"}, 10), 150);
    }
    const std::string log = opt_.state + "/log";
    out += "\n== player log (the last 64 kB)\n" + (sl::fs::exists(log) ? sl::fs::read_tail(log, 65536) : std::string("(none)\n"));
    // the unit's own values lk puts on the kernel command line, which the kernel log repeats: its serial number and a
    // per-device code; not for a file that goes into a bug report
    for (const char* key : {"androidboot.serialno=", "androidboot.tu_code="}) {
        const size_t klen = std::strlen(key);
        for (size_t at = out.find(key); at != std::string::npos; at = out.find(key, at + klen)) {
            size_t end = out.find_first_of(" \n\"", at + klen);
            if (end == std::string::npos) end = out.size();
            out.replace(at + klen, end - at - klen, "(hidden)");
        }
    }
    return out;
}

// A backup back: its [settings] as if saved on the page, its [network] only with network=on (on trial, like the
// page's network form).  Nothing is applied when the file does not parse or a setting in it is refused
std::string App::restore_backup(const std::map<std::string, std::string>& form) {
    auto it = form.find("backup");
    if (it == form.end() || it->second.empty()) return sl::json_fail("no backup file");
    std::map<std::string, std::string> set, net;
    std::string err, unit;
    if (!backup_parse(it->second, &set, &net, &err, &unit)) return sl::json_fail(err);
    // a page password from the file only where the page has one already (the restore then came with it): a first
    // password is set on the page, with the button (save_settings)
    bool had_password;
    {
        std::lock_guard<std::mutex> l(cfg_mu_);
        had_password = !cfg_.web_password.empty();
    }
    const bool pw_dropped = !had_password && set.erase("web_password") > 0;
    // nor where updates come from or how they are checked (the guarded settings): on a page without a password they
    // change on the Updates card, with the button; the rest of the backup is restored
    std::string update_skipped;
    if (!had_password && gates_) {
        std::lock_guard<std::mutex> l(cfg_mu_);
        std::string e;
        for (const auto& k : guarded_changes(set, &e)) {
            update_skipped += (update_skipped.empty() ? "" : ", ") + k;
            set.erase(k);
        }
    }
    // from another Link (or an older backup that names none): this one keeps its own name, host name and address,
    // so a second Link set up from the first's backup is not its twin on the network
    const bool same_unit = !unit.empty() && unit == node_;
    std::string kept;
    if (!same_unit && set.erase("name")) kept = "the player name";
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
    if (!update_skipped.empty()) j.add("update_skipped", update_skipped);
    auto want = form.find("network");
    if (want != form.end() && want->second == "on" && !net.empty() && net_.enabled()) {
        std::string note;
        const NetworkSettings cur = net_.load();
        auto nf = backup_network_form(net, cur.wifi_ssid, &note);
        if (!same_unit) {
            nf["hostname"] = cur.hostname;
            nf["mode"] = cur.address.empty() ? "dhcp" : "static";
            nf["address"] = cur.address;
            nf["gateway"] = cur.gateway;
            nf["dns"] = cur.dns;
            kept += std::string(kept.empty() ? "" : ", ") + "the host name and address";
        }
        j.raw("network", net_.save(nf));
        if (!note.empty()) j.add("note", note);
    }
    if (pw_dropped) j.add("password_skipped", true);
    if (!kept.empty()) j.add("kept", kept);
    return j.str();
}

bool App::test_gates() {
    if constexpr (ON_DEVICE) return false;   // (the Link has its gates anyway)
    const char* t = std::getenv("SL_TEST_GATES");   // NOLINT(concurrency-mt-unsafe): read at construction
    return t && std::string(t) == "1";
}

std::string App::press_file() const {
    if (ON_DEVICE) return "/run/sendspin-link.press";
    return gates_ ? opt_.state + "/test-press" : std::string();
}

// with_press: run now when the page has a password (it vouches for whoever asks) or where no gate applies (a PC
// build); else wait for the button (app.h)
std::string App::with_press(const std::string& what, std::function<std::string()> run, std::function<void()> dropped,
                            bool always) {
    if (stopping_.load()) {
        if (dropped) dropped();
        return sl::json_fail("the player is stopping");
    }
    bool has_password;
    {
        std::lock_guard<std::mutex> l(cfg_mu_);
        has_password = !cfg_.web_password.empty();
    }
    if (!gates_) return run();
    // the password vouches: no press, but still off the web server's thread (a download takes minutes): a job whose
    // answer the page reads from the status, as after a press
    if (has_password && !always) return start_job(what, std::move(run), dropped);
    const int64_t now = sl::mono_ms();
    std::lock_guard<std::mutex> l(press_mu_);
    if (press_busy_) {
        if (dropped) dropped();
        return sl::json_fail("the Link is still doing the last thing confirmed with its button");
    }
    if (press_) {
        LOGW("button", "\"%s\" asked for while \"%s\" waited for the button: both cancelled", what.c_str(), press_->what.c_str());
        if (press_->dropped) press_->dropped();
        press_.reset();
        if (dropped) dropped();
        return sl::json_fail("something else was waiting for the Link's button: both cancelled. Ask again");
    }
    std::erase_if(press_asked_, [now](int64_t t) { return now - t > PRESS_LIMIT_SPAN_MS; });
    if (press_asked_.size() >= PRESS_LIMIT) {
        LOGW("button", "\"%s\" refused: the button asked for %zu times in 10 minutes", what.c_str(), press_asked_.size());
        if (dropped) dropped();
        return sl::json_fail("the button was asked for too often: wait a few minutes, or give this page a password");
    }
    press_asked_.push_back(now);
    press_ = std::make_unique<PressWait>(PressWait{what, std::move(run), std::move(dropped), now + PRESS_WAIT_MS, ++press_ids_});
    LOGI("button", "waiting %lld s for a press of the action button to %s", static_cast<long long>(PRESS_WAIT_MS / 1000), what.c_str());
    return sl::Json().add("ok", true).add("press", true).add("within", static_cast<int>(PRESS_WAIT_MS / 1000))
        .add("id", press_->id).add("what", what).str();
}

bool App::take_press() {
    std::lock_guard<std::mutex> l(press_mu_);
    if (!press_ || press_busy_ || press_->until <= sl::mono_ms()) return false;
    std::unique_ptr<PressWait> p = std::move(press_);
    LOGI("button", "pressed: %s", p->what.c_str());
    hw_->leds_confirm(false);
    hw_->leds_authorized();
    launch(std::move(p));
    return true;
}

void App::launch(std::unique_ptr<PressWait> p) {
    if (press_worker_.joinable()) press_worker_.join();   // (the last one has finished: press_busy_ was 0)
    press_busy_ = p->id;
    // (a thread of its own: a download takes minutes, and the main loop keeps the LEDs and the button going)
    press_worker_ = std::thread([this, p = std::move(p)] {
        std::string answer;
        {
            sl::proc::Cancel::Scope scope(&press_cancel_);   // (the stop kills its scripts: press_join)
            answer = p->run();
        }
        std::lock_guard<std::mutex> g(press_mu_);
        press_done_id_ = p->id;
        press_done_ = answer;
        press_busy_ = 0;
    });
}

std::string App::start_job(const std::string& what, std::function<std::string()> run, const std::function<void()>& dropped) {
    if (stopping_.load()) {
        if (dropped) dropped();
        return sl::json_fail("the player is stopping");
    }
    std::lock_guard<std::mutex> l(press_mu_);
    if (press_busy_ || press_) {
        if (dropped) dropped();   // (an upload's file: not left on userdata)
        return sl::json_fail("the Link is busy with another request: try again in a moment");
    }
    auto p = std::make_unique<PressWait>(PressWait{what, std::move(run), {}, 0, ++press_ids_});
    const auto id = static_cast<int>(p->id);
    LOGI("page", "%s", what.c_str());
    launch(std::move(p));
    return sl::Json().add("ok", true).add("job", id).str();
}

void App::press_tick() {
    bool waiting;
    {
        std::lock_guard<std::mutex> l(press_mu_);
        if (press_ && press_->until <= sl::mono_ms()) {
            LOGI("button", "not pressed within %lld s: not done (%s)", static_cast<long long>(PRESS_WAIT_MS / 1000), press_->what.c_str());
            if (press_->dropped) press_->dropped();
            press_.reset();
        }
        waiting = press_ != nullptr;
    }
    hw_->leds_confirm(waiting || client_events_.window_wanted());   // (a server waits to pair: the same)
}

void App::press_status(sl::Json& j) {
    std::lock_guard<std::mutex> l(press_mu_);
    if (press_) {
        int64_t left = (press_->until - sl::mono_ms() + 999) / 1000;
        j.raw("press", sl::Json().add("id", press_->id).add("what", press_->what).add("left", left > 0 ? left : 0).str());
    }
    if (press_busy_) j.add("press_busy", press_busy_);
    if (press_done_id_) j.raw("press_done", sl::Json().add("id", press_done_id_).raw("result", press_done_).str());
}

void App::press_join() {
    {
        std::lock_guard<std::mutex> l(press_mu_);
        if (press_ && press_->dropped) press_->dropped();
        press_.reset();
    }
    // an action still running (a download, the access point's join: minutes) is not waited out: its scripts are
    // killed, so it ends at once.  link-update leaves nothing half done (staged files are checked by their sums);
    // link-net's apply, confirm and revert are shielded (NetControl::join), so a stop during the join's wait
    // reverts its trial.  A killed Wi-Fi test may leave its wpa_supplicant until the next network change
    press_cancel_.cancel();
    if (press_worker_.joinable()) press_worker_.join();
}
