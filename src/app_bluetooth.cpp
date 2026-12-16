// sendspin-link: Bluetooth audio in the App (bt_audio.h): its start, its turn at the output, the phone's volume, the
// page's and Home Assistant's actions
#include "app.h"
#include "util/clock.h"
#include "util/log.h"

using sl::mono_ms;
using sendspin::SendspinControllerCommand;

void App::start_bluetooth() {
    if (!ON_LINK || !net_.enabled()) return;   // (the Link's Linux, where link-bt loads the driver)
    radio_ = std::make_unique<BtRadio>();
    Output* out = out_.get();
    BtAudio::Hooks h;
    h.granted = [this] { return owner_.load() == Owner::BLUETOOTH ? bt_grant_.load() : 0u; };
    h.configure = [this, out](uint32_t rate) {
        std::lock_guard<std::mutex> l(out_mu_);
        return owner_.load() == Owner::BLUETOOTH && out->configure(rate, 2, 16);
    };
    h.write = [this, out](const uint8_t* d, size_t n, uint32_t t) {
        std::lock_guard<std::mutex> l(out_mu_);
        if (owner_.load() != Owner::BLUETOOTH) return OutputFns::NOT_OURS;
        return out->write(d, n, t);
    };
    h.buffered = [this, out] {
        std::lock_guard<std::mutex> l(out_mu_);
        return owner_.load() == Owner::BLUETOOTH ? out->buffered_frames() : -1L;
    };
    h.volume = [this](int pct) { bt_volume_req_.store(pct); };   // (the main loop applies it: bt_tick)
    // the output's DMA (4 periods of 10 ms) and the DAC's own
    h.output_latency_ms = 40 + static_cast<int64_t>(opt_.latency_ms);
    bt_ = std::make_unique<BtAudio>(*radio_, opt_.state + "/bluetooth-paired", h);
    radio_->off_if_left_on();
}

// The main loop: the setting followed, the pairing light, the phone's volume both ways, and whose the output is
void App::bt_tick() {
    if (!bt_) return;
    bool want;
    std::string name;
    {
        std::lock_guard<std::mutex> l(cfg_mu_);
        want = cfg_.bluetooth_audio;
        name = cfg_.name;
    }
    const int64_t now = mono_ms();
    if (want && !bt_->running() && now >= bt_retry_ms_) {
        if (!bt_->start(name)) {
            bt_retry_ms_ = now + 30000;
            LOGW("bt-audio", "did not start: tried again in 30 s");
        }
    } else if (!want && bt_->running()) {
        bt_->stop();
    }
    hw_.leds_bt_pairing(bt_->running() && bt_->pairing());
    if (bt_->running()) bt_->tick();

    // the phone's volume slider sets this player's volume (as the knob does); this player's volume, from anywhere,
    // goes back to the phone
    if (const int v = bt_volume_req_.exchange(-1); v >= 0) {
        const auto u = static_cast<uint8_t>(std::clamp(v, 0, 100));
        player_listener_.vol.store(u);
        player_listener_.volume(u, player_listener_.muted.load());
        player_->update_volume(u);
        hw_.leds_volume(u);
        bt_vol_sent_ = u;
    }
    if (const int cur = player_listener_.vol.load(); cur != bt_vol_sent_) {
        bt_->set_volume(cur);
        bt_vol_sent_ = cur;
    }

    // Whose the output is: the newest wins
    const bool s = bt_->streaming();
    if (s && !bt_prev_) {
        bt_want_take_ = true;      // the phone just started: it takes the output, whatever plays
        bt_paused_phone_ = false;
    }
    bt_prev_ = s;
    const Owner o = owner_.load();
    if (o != Owner::BLUETOOTH || !player_listener_.playing()) bt_block_stream_.store(false);
    if (!s) {
        bt_want_take_ = false;
        out_yield_.store(false);
        if (o == Owner::BLUETOOTH) {
            std::unique_lock<std::mutex> l(out_mu_, std::try_to_lock);
            if (l.owns_lock() && owner_.load() == Owner::BLUETOOTH) {
                out_->close();
                owner_.store(Owner::NONE);
                LOGI("bt-audio", "the phone stopped: the output let go");
            }
        }
        return;
    }
    if (o == Owner::BLUETOOTH) return;
    const bool other = (o == Owner::STREAM && player_listener_.playing()) || o == Owner::TONE;
    if (!bt_want_take_ && other) {
        // a stream newer than the phone's has the output: the phone paused, once
        if (o == Owner::STREAM && !bt_paused_phone_) {
            bt_->key(Avrcp::PAUSE);
            bt_paused_phone_ = true;
            LOGI("bt-audio", "Music Assistant plays here: the phone paused");
        }
        return;
    }
    out_yield_.store(true);   // (the stream lets go of the lock at its next write: app.cpp)
    std::unique_lock<std::mutex> l(out_mu_, std::try_to_lock);   // (the next tick tries again)
    if (!l.owns_lock()) return;
    bt_take(owner_.load() == Owner::STREAM && player_listener_.playing());
}

// out_mu_ held: the output Bluetooth's (Music Assistant paused here first when it plays)
void App::bt_take(bool pause_server) {
    if (pause_server) {
        using C = SendspinControllerCommand;
        if (controller_listener_.can(C::PAUSE)) controller_->send_command({.command = C::PAUSE});
        else if (controller_listener_.can(C::STOP)) controller_->send_command({.command = C::STOP});
        bt_block_stream_.store(true);
        LOGI("bt-audio", "a phone plays: Music Assistant paused here");
    }
    const Owner o = owner_.load();
    if (o == Owner::MONITOR) LOGI("monitor", "a phone plays over Bluetooth: the input off this Link's outputs");
    if (o == Owner::TONE) LOGI("tone", "a phone plays over Bluetooth: the test tone stops");
    if (o != Owner::NONE) out_->close();
    owner_.store(Owner::BLUETOOTH);
    bt_grant_.fetch_add(1);
    bt_want_take_ = false;
    out_yield_.store(false);
    LOGI("bt-audio", "the phone has the output");
}

// The page's POST /api/bluetooth and Home Assistant's button: action=pair (a pairing window), stop_pairing,
// forget&addr=AA:BB:..
std::string App::bluetooth_action(const std::map<std::string, std::string>& form) {
    if (!bt_) return sl::json_fail("no Bluetooth on this build");
    const auto get = [&](const char* k) {
        auto it = form.find(k);
        return it == form.end() ? std::string() : it->second;
    };
    const std::string a = get("action");
    if (a == "forget") {
        if (!bt_->forget(get("addr"))) return sl::json_fail("no such phone paired");
        return sl::json_ok(true);
    }
    if (a != "pair" && a != "stop_pairing") return sl::json_fail("unknown action");
    if (!bt_->running()) return sl::json_fail("Bluetooth audio is off: turn it on first");
    const int secs = a == "pair" ? BtAudio::PAIR_SECONDS : 0;
    if (!bt_->pair(secs)) return sl::json_fail("the Bluetooth radio did not take it");
    return sl::Json().add("ok", true).add("seconds", secs).str();
}
