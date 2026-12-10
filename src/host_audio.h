// sendspin-link: host (PC) stand-ins for the Android audio classes, for protocol tests against a real server
// from a Linux box.  Same interface as opensl_output.h / alsa_capture.h.  The output plays nothing: a thread
// takes 10 ms of audio every 10 ms of steady clock and reports it played, so the library's sync runs as on a
// device.  The capture is a 440 Hz tone at -20 dBFS (the signal reads present), or silence with
// SENDSPIN_LINK_SILENT=1.
#pragma once

#include "sendspin/client.h"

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

class OpenSLOutput {
public:
    using PlayedFn = std::function<void(uint32_t frames, int64_t finish_us)>;
    OpenSLOutput(int64_t latency_us, PlayedFn played) : latency_us_(latency_us), played_(std::move(played)) {}
    ~OpenSLOutput() { close(); }

    bool configure(uint32_t rate, uint8_t channels, uint8_t bits) {
        if (running_ && rate == rate_ && channels == channels_ && bits == bits_) return true;
        close();
        rate_ = rate; channels_ = channels; bits_ = bits;
        frame_bytes_ = static_cast<size_t>(channels) * (bits / 8);
        { std::lock_guard<std::mutex> l(mu_); ring_.assign(rate / 2 * frame_bytes_, 0); fill_ = 0; }
        running_ = true;
        thr_ = std::thread([this] { run(); });
        fprintf(stderr, "output (host): %u Hz, %u ch, %u bit, simulated\n", rate, channels, bits);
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
    void set_volume(uint8_t v) { fprintf(stderr, "output (host): volume %u\n", v); }
    void set_muted(bool m) { fprintf(stderr, "output (host): %s\n", m ? "muted" : "unmuted"); }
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
                if (total - last_report >= rate_ * 10ULL) { fprintf(stderr, "output (host): %llu s played\n", (unsigned long long)(total / rate_)); last_report = total; }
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
        fprintf(stderr, "capture (host): %s\n", silent_ ? "silence" : "440 Hz tone at -20 dBFS");
        return true;
    }
    void stop() { running_ = false; if (thr_.joinable()) thr_.join(); }
    void set_streaming(bool on) { streaming_ = on; }
    bool streaming() const { return streaming_; }
    void set_threshold(double) {}
    void set_absent_hold_ms(uint32_t) {}
    bool signal_present() const { return !silent_; }
    float level_dbfs() const { return silent_ ? -120.0f : -23.0f; }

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
            if (streaming_) sink_(reinterpret_cast<const uint8_t*>(buf.data()), buf.size() * 2, sendspin::SendspinClient::now_us() - 20000);
        }
    }
    SinkFn sink_;
    bool silent_;
    std::atomic<bool> running_{false}, streaming_{false};
    std::thread thr_;
};
