// sendspin-link: host (PC) stand-ins for the Link's audio and hardware classes, for protocol tests against a real server
// from a Linux box.  Same interface as alsa_output.h, alsa_capture.h and link_hw.h.  The output plays nothing: a thread
// takes 10 ms of audio every 10 ms of steady clock and reports it played, so the library's sync runs as on a
// device.  The capture is a 440 Hz tone at -20 dBFS (the signal reads present), or silence with
// SENDSPIN_LINK_SILENT=1.
#pragma once

#include "util/log.h"

#include "sendspin/client.h"
#include "crossover.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

class HostOutput {
public:
    using PlayedFn = std::function<void(uint32_t frames, int64_t finish_us)>;
    HostOutput(int64_t latency_us, PlayedFn played) : latency_us_(latency_us), played_(std::move(played)) {}
    ~HostOutput() { close(); }

    bool configure(uint32_t rate, uint8_t channels, uint8_t bits) {
        if (running_ && rate == rate_ && channels == channels_ && bits == bits_) return true;
        close();
        rate_ = rate; channels_ = channels; bits_ = bits;
        frame_bytes_ = static_cast<size_t>(channels) * (bits / 8);
        { std::lock_guard<std::mutex> l(mu_); ring_.assign(rate / 2 * frame_bytes_, 0); fill_ = 0; }
        running_ = true;
        thr_ = std::thread([this] { run(); });
        LOGI("host", "output: %u Hz, %u ch, %u bit, simulated", rate, channels, bits);
        return true;
    }
    size_t write(const uint8_t*, size_t len, uint32_t timeout_ms) {
        std::unique_lock<std::mutex> l(mu_);
        room_.wait_for(l, std::chrono::milliseconds(timeout_ms), [&] { return ring_.size() - fill_ >= frame_bytes_ || !running_; });
        size_t n = std::min(len, ring_.size() - fill_);
        n -= n % frame_bytes_;
        fill_ += n;
        return n;
    }
    void clear() { std::lock_guard<std::mutex> l(mu_); fill_ = 0; }
    long buffered_frames() { std::lock_guard<std::mutex> l(mu_); return frame_bytes_ ? static_cast<long>(fill_ / frame_bytes_) : -1; }
    void set_bass(const BassConfig&) {}
    void set_tone(const ToneConfig&) {}
    void set_sub_trim(int) {}
    void set_digital_att(int) {}
    uint32_t underruns() const { return 0; }
    uint32_t stalls() const { return 0; }
    void close() {
        if (!running_) return;
        running_ = false;
        room_.notify_all();
        if (thr_.joinable()) thr_.join();
    }

private:
    void run() {
        const size_t chunk = rate_ / 100 * frame_bytes_;
        auto next = std::chrono::steady_clock::now();
        uint64_t total = 0, last_report = 0;
        while (running_) {
            next += std::chrono::milliseconds(10);
            std::this_thread::sleep_until(next);
            size_t got;
            { std::lock_guard<std::mutex> l(mu_); got = std::min(fill_, chunk); fill_ -= got; }
            room_.notify_one();
            if (got) {
                uint32_t frames = static_cast<uint32_t>(got / frame_bytes_);
                played_(frames, sendspin::SendspinClient::now_us() + latency_us_);
                total += frames;
                if (total - last_report >= rate_ * 10ULL) { LOGI("host", "output: %llu s played", (unsigned long long)(total / rate_)); last_report = total; }
            }
        }
    }
    int64_t latency_us_;
    PlayedFn played_;
    uint32_t rate_ = 0; uint8_t channels_ = 0, bits_ = 0; size_t frame_bytes_ = 0;
    std::vector<uint8_t> ring_; size_t fill_ = 0;
    std::mutex mu_; std::condition_variable room_;
    std::atomic<bool> running_{false};
    std::thread thr_;
};

class AlsaCapture {
public:
    using SinkFn = std::function<void(const uint8_t* pcm, size_t len, int64_t capture_us)>;
    static constexpr uint32_t RATE = 48000;
    static constexpr uint8_t CHANNELS = 2;
    AlsaCapture(int, double, SinkFn sink) : sink_(std::move(sink)), silent_(getenv("SENDSPIN_LINK_SILENT") != nullptr) {}
    ~AlsaCapture() { stop(); }
    bool start() {
        running_ = true;
        thr_ = std::thread([this] { run(); });
        LOGI("host", "capture: %s", silent_ ? "silence" : "440 Hz tone at -20 dBFS");
        return true;
    }
    void stop() { running_ = false; if (thr_.joinable()) thr_.join(); }
    void set_streaming(bool on) { streaming_ = on; }
    bool streaming() const { return streaming_; }
    void set_threshold(double) {}
    void set_absent_hold_ms(uint32_t) {}
    bool signal_present() const { return !silent_; }
    float level_dbfs() const { return silent_ ? -120.0f : -23.0f; }
    uint32_t overruns() const { return 0; }
    uint32_t stalls() const { return 0; }
    void set_bits(int bits) { bits_ = bits == 24 ? 24 : 16; }
    int bits() const { return bits_; }
    void set_monitor(SinkFn) {}
    float peak_dbfs() const { return silent_ ? -120.0f : -20.0f; }
    bool clipping() const { return false; }
    uint32_t clips() const { return 0; }

private:
    void run() {
        std::vector<int16_t> buf(RATE / 50 * CHANNELS);   // 20 ms
        double ph = 0, step = 2 * M_PI * 440.0 / RATE;
        auto next = std::chrono::steady_clock::now();
        while (running_) {
            next += std::chrono::milliseconds(20);
            std::this_thread::sleep_until(next);
            for (size_t i = 0; i < buf.size(); i += 2) {
                int16_t s = silent_ ? 0 : static_cast<int16_t>(3277 * std::sin(ph));
                buf[i] = buf[i + 1] = s;
                ph += step;
            }
            if (!streaming_) continue;
            if (bits_ == 16) {
                sink_(reinterpret_cast<const uint8_t*>(buf.data()), buf.size() * 2, sendspin::SendspinClient::now_us() - 20000);
                continue;
            }
            std::vector<uint8_t> p(buf.size() * 3);   // 24-bit, three bytes a sample: the 16-bit value shifted up
            for (size_t i = 0; i < buf.size(); i++) {
                auto v = static_cast<uint32_t>(static_cast<int32_t>(buf[i]) * 256);
                p[i * 3] = static_cast<uint8_t>(v);
                p[i * 3 + 1] = static_cast<uint8_t>(v >> 8);
                p[i * 3 + 2] = static_cast<uint8_t>(v >> 16);
            }
            sink_(p.data(), p.size(), sendspin::SendspinClient::now_us() - 20000);
        }
    }
    SinkFn sink_;
    bool silent_;
    int bits_ = 16;
    std::atomic<bool> running_{false}, streaming_{false};
    std::thread thr_;
};

// The Link's controls, LEDs and mixer: none.  The volume and mute go to the log
class HostHw {
public:
    enum class Input { RCA, OPTICAL, COAX };
    enum class InputMode { AUTO, RCA, OPTICAL, COAX };
    explicit HostHw(int) {}
    std::function<void(int)> on_sub_trim;
    std::function<void(int)> on_digital_att;
    void set_digital_out(bool) {}
    bool digital_no_pcm() const { return false; }
    void route_init() {}
    void set_volume(uint8_t v, bool m) {
        if (v != volume_) LOGI("host", "output: volume %u", v);
        if (m != muted_ || first_) LOGI("host", "output: %s", m ? "muted" : "unmuted");
        volume_ = v;
        muted_ = m;
        first_ = false;
    }
    void set_output_options(bool, int, int) {}
    void set_adc_gain(int) {}
    void set_hp_mutes_rca(bool) {}
    void set_bass(const BassConfig&) {}
    void set_input_mode(InputMode) {}
    void set_coax_first(bool) {}
    bool poll_input() { return false; }
    Input input() const { return Input::RCA; }
    bool headphones() const { return false; }
    static const char* name(Input) { return "-"; }
    void leds_volume(uint8_t, bool = true) {}
    void leds_ready(uint8_t) {}
    void leds_connected() {}
    void leds_tick() {}
    void leds_off() {}
    void leds_hold(int, int) {}
    void leds_reset_done() {}
    void leds_setup(int) {}
    void leds_confirm(bool) {}
    void leds_bt_pairing(bool) {}
    void leds_muted(bool) {}
    void leds_net_down(bool) {}
    void leds_visual(bool, uint16_t, long, bool) {}
    void leds_visual_off() {}
    void leds_identify() {}
    void leds_authorized() {}
    void set_led_brightness(int) {}
    void set_led_volume(bool) {}
    void set_status_light(bool) {}
    void leds_status_ok(bool) {}
    void leds_status_music(int32_t) {}
    bool start_controls() { return true; }
    int take_knob() { return 0; }
    int take_presses() { return 0; }
    int held_ms() const { return 0; }
    bool take_long_hold(int) { return false; }

private:
    uint8_t volume_ = 255;
    bool muted_ = false, first_ = true;
};
