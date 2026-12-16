// sendspin-link: sendspin-cpp's listeners for the player and the source roles, and the network provider
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "sendspin/client.h"
#include "sendspin/color_role.h"
#include "sendspin/controller_role.h"
#include "sendspin/player_role.h"
#include "sendspin/source_role.h"
#include "sendspin/visualizer_role.h"
#include "util/clock.h"
#include "util/log.h"

// The output as the player listener drives it, whichever backend it is.  The output has one owner at a time (the
// stream, the local monitor, the test tone: App); configure takes it for the stream from whoever has it, and write
// answers NOT_OURS once another owner took it meanwhile (the stream then takes it back)
struct OutputFns {
    static constexpr size_t NOT_OURS = SIZE_MAX;
    std::function<bool(uint32_t, uint8_t, uint8_t)> configure;
    std::function<size_t(const uint8_t*, size_t, uint32_t)> write;
    std::function<void()> clear;
};

struct Player : sendspin::PlayerRoleListener {
    OutputFns out;
    std::function<void(uint8_t, bool)> volume;      // the volume and mute as they now are
    sendspin::AudioFormat fmt{};
    bool open = false;
    std::atomic<uint32_t> rate{0};                  // the stream's format, for the status page
    std::atomic<uint8_t> bits{0};
    std::atomic<int64_t> last_audio_ms{0};
    std::atomic<uint8_t> vol{100};
    std::atomic<bool> muted{false};
    std::atomic<bool> shown{false};                 // a change to show on the LEDs (main loop)
    std::atomic<int64_t> retry_ms{0};               // a failed open of this format is tried again from then
    std::function<void()> started;                  // a new stream from the server (main loop)

    size_t on_audio_output(std::span<const uint8_t> pcm, const sendspin::AudioFormat& format, uint32_t timeout_ms) override {
        // first: playing() holds from the first chunk on, also while the output is handed over (the monitor and the
        // test tone look at it before they take the output)
        if (!pcm.empty()) last_audio_ms.store(sl::mono_ms());
        for (int tries = 0; tries < 2; tries++) {
            if (!open || format != fmt) {
                // the same format that just failed: dropped until it is time to try again (not reopened, and logged,
                // with every chunk)
                if (!open && format == fmt && sl::mono_ms() < retry_ms.load()) return pcm.size();
                open = out.configure(format.sample_rate, format.channels, format.bits_per_sample);
                fmt = format;
                rate.store(format.sample_rate);
                bits.store(format.bits_per_sample);
                if (!open) {   // unplayable: drop rather than stall the sync task
                    retry_ms.store(sl::mono_ms() + 2000);
                    return pcm.size();
                }
            }
            const size_t n = out.write(pcm.data(), pcm.size(), timeout_ms);
            if (n != OutputFns::NOT_OURS) return n;
            open = false;   // the monitor or the test tone had it meanwhile: taken back
        }
        return 0;
    }
    // a new stream: newer than whatever took the output meanwhile (a phone), and its format tried at once
    void on_stream_start() override {
        retry_ms.store(0);
        if (started) started();
    }
    void on_stream_end() override { out.clear(); }
    void on_volume_changed(uint8_t v) override { vol.store(v); volume(v, muted.load()); shown.store(true); }
    void on_mute_changed(bool m) override { muted.store(m); volume(vol.load(), m); }
    bool playing() const { return sl::mono_ms() - last_audio_ms.load() < 1500; }
};

// The server's controller state: the commands it takes now (a live source has no pause, no next) and the group's
// volume.  Its callbacks come on the main loop (client loop()); the page reads it from its own thread
struct Controller : sendspin::ControllerRoleListener {
    std::atomic<uint32_t> supported{0};            // a bit for each SendspinControllerCommand
    std::atomic<int> group_volume{-1};             // -1: no state (no server)
    void on_controller_state(const sendspin::ServerStateControllerObject& s) override {
        uint32_t m = 0;
        for (auto c : s.supported_commands) m |= 1u << static_cast<unsigned>(c);
        if (supported.exchange(m) != m) {
            static constexpr const char* NAMES[] = {"play", "pause", "stop", "next", "previous", "volume", "mute",
                                                    "repeat_off", "repeat_one", "repeat_all", "shuffle", "unshuffle",
                                                    "switch", "seek", "seek_relative"};
            std::string list;
            for (unsigned i = 0; i < sizeof NAMES / sizeof *NAMES; i++)
                if (m & (1u << i)) list += std::string(list.empty() ? "" : " ") + NAMES[i];
            LOGI("controller", "the server offers: %s", list.empty() ? "nothing" : list.c_str());
        }
        group_volume.store(s.volume);
    }
    void on_controller_state_clear() override {
        supported.store(0);
        group_volume.store(-1);
    }
    bool can(sendspin::SendspinControllerCommand c) const { return supported.load() & (1u << static_cast<unsigned>(c)); }
};

// Pairing with a Sendspin server by a code (the server asks; the code shows on the settings page, which is this
// device's "display"; a press of the action button opens the pairing window that admits it).  Callbacks on the main
// loop; the page reads it from its own thread
struct ClientEvents : sendspin::SendspinClientListener {
    std::mutex mu;
    std::string code;                    // "123-456" while one is shown
    std::string last;                    // how the last attempt ended
    // An attempt waits for the button: since when (0: none).  The press admits whichever server asks, so the wait
    // ends after a minute, at most three are taken in 10 minutes (a host that keeps asking cannot keep the ring
    // blinking until someone presses for another reason), and while music plays here the press stays play/pause
    // (app.cpp)
    std::atomic<int64_t> window_since_ms{0};
    std::vector<int64_t> asks;                 // the waits taken of the last 10 minutes (main loop)
    static constexpr int64_t WINDOW_MS = 60000;
    bool window_wanted() const {
        const int64_t t = window_since_ms.load();
        return t && sl::mono_ms() - t < WINDOW_MS;
    }
    void on_pairing_attempt(std::string_view) override {
        std::lock_guard<std::mutex> l(mu);
        last = "pairing with a server";
        LOGI("pairing", "a server asks to pair");
    }
    void on_paired(std::string_view) override {
        std::lock_guard<std::mutex> l(mu);
        last = "paired";
        LOGI("pairing", "paired");
    }
    void on_pairing_aborted(std::string_view, sendspin::SendspinPairAbortReason r) override {
        static constexpr const char* WHY[] = {"timed out", "another attempt", "method not supported",
                                              "the code did not match", "cancelled", "unknown"};
        auto i = static_cast<unsigned>(r);
        const char* why = i < sizeof WHY / sizeof *WHY ? WHY[i] : "unknown";
        std::lock_guard<std::mutex> l(mu);
        last = std::string("not paired: ") + why;
        LOGI("pairing", "not paired: %s", why);
    }
    void on_pairing_code(std::string_view c, sendspin::SendspinPairingCodeFormat) override {
        std::lock_guard<std::mutex> l(mu);
        code = c.size() == 6 ? std::string(c.substr(0, 3)) + "-" + std::string(c.substr(3)) : std::string(c);
        LOGI("pairing", "a pairing code is shown on the settings page");
    }
    void on_clear_pairing_code() override {
        std::lock_guard<std::mutex> l(mu);
        code.clear();
    }
    void on_open_pairing_window() override {
        const int64_t now = sl::mono_ms();
        std::erase_if(asks, [now](int64_t t) { return now - t > 600000; });
        if (asks.size() >= 3) {
            LOGW("pairing", "a server asks again: more than three asks in 10 minutes, not offered to the button");
            return;
        }
        asks.push_back(now);
        window_since_ms.store(now);
        LOGI("pairing", "waiting a minute for a press of the action button to allow pairing (not while music plays here)");
    }
    void on_close_pairing_window() override { window_since_ms.store(0); }
};

// The visualizer's data (loudness, beats), delivered by the library at each frame's display time on its drain thread;
// the main loop draws the latest on the ring
struct Visual : sendspin::VisualizerRoleListener {
    std::atomic<uint16_t> loudness{0};
    std::atomic<int64_t> loudness_ms{-100000}, beat_ms{-100000}, real_beat_ms{-100000};
    std::atomic<bool> downbeat{false}, streaming{false};
    void on_loudness(int64_t, uint16_t l) override {
        loudness.store(l);
        loudness_ms.store(sl::mono_ms());
    }
    void on_beat(int64_t, bool down) override {
        const int64_t now = sl::mono_ms();
        downbeat.store(down);
        beat_ms.store(now);
        real_beat_ms.store(now);
    }
    // An onset (a transient, from the server's live analysis): a beat where the track has no beats.  Music Assistant
    // has beats only for tracks it has analysed; a live input (the line-in, a radio stream) gets onsets alone
    void on_peak(int64_t, uint8_t) override {
        const int64_t now = sl::mono_ms();
        if (now - real_beat_ms.load() < 4000) return;
        downbeat.store(false);
        beat_ms.store(now);
    }
    void on_visualizer_stream_started(const sendspin::VisualizerStream&) override { streaming.store(true); }
    void on_visualizer_stream_end() override { streaming.store(false); }
    void on_visualizer_stream_clear() override { streaming.store(false); }
};

// The colour role: the server's palette for what plays (from its artwork), the dominant colour else the accent, as
// 0xRRGGBB (-1: none).  Callbacks on the main loop
struct Colour : sendspin::ColorRoleListener {
    std::atomic<int32_t> rgb{-1};
    void on_color(const sendspin::ServerColorStateObject& c) override {
        const auto& pick = c.primary ? c.primary : c.accent;
        rgb.store(pick ? static_cast<int32_t>((*pick)[0] << 16 | (*pick)[1] << 8 | (*pick)[2]) : -1);
    }
    void on_color_clear() override { rgb.store(-1); }
};

template <typename Capture>
struct Source : sendspin::SourceRoleListener {
    Capture* cap = nullptr;
    void on_streaming_started() override { LOGI("source", "streaming"); cap->set_streaming(true); }
    void on_streaming_stopped() override { LOGI("source", "stopped"); cap->set_streaming(false); }
};

struct Net : sendspin::SendspinNetworkProvider {
    bool is_network_ready() override { return true; }
};
