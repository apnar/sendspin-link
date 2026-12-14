// sendspin-link: line-in capture straight from ALSA (alsa_capture.h says why)
#include "alsa_capture.h"
#include "util/clock.h"
#include "util/log.h"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <chrono>
#include <thread>
#include <cstdio>
#include <cstring>
#include <vector>

AlsaCapture::AlsaCapture(int device, double threshold_dbfs, SinkFn sink, PcmFactory pcm, ClockFn now)
    : device_(device), sink_(std::move(sink)), make_pcm_(std::move(pcm)), now_(std::move(now)) {
    set_threshold(threshold_dbfs);
    if (!make_pcm_) {
        make_pcm_ = [device] {
            char path[64];
            std::snprintf(path, sizeof path, "/dev/snd/pcmC%dD%dc", CARD, device);
            return kernel_pcm(path, "capture");
        };
    }
    if (!now_) now_ = sl::audio_us;
}

bool AlsaCapture::open_pcm() {
    auto pcm = make_pcm_();
    PcmConfig c;
    c.capture = true;
    c.rate = RATE;
    c.channels = CHANNELS;
    c.sample_bits = bits_ == 24 ? 32 : 16;
    c.period = PERIOD_FRAMES;
    c.periods = PERIODS;   // a full buffer is an overrun: recover() starts again
    if (!pcm || !pcm->open(c)) return false;
    pcm_ = std::move(pcm);
    return true;
}

bool AlsaCapture::recover() {
    if (!pcm_->prepare() || !pcm_->start()) {
        LOGW("capture", "start: %s", sl::log::err().c_str());
        return false;
    }
    return true;
}

bool AlsaCapture::start() {
    if (!open_pcm()) return false;
    run_.store(true);
    thread_ = std::thread([this] { run(); });
    LOGI("capture", "card %d device %d, %u Hz %u ch %d-bit, %u ms periods", CARD, device_, RATE, CHANNELS, bits_,
                 PERIOD_FRAMES * 1000 / RATE);
    return true;
}

void AlsaCapture::stop() {
    run_.store(false);
    if (thread_.joinable()) thread_.join();
    if (pcm_) { pcm_->close(); pcm_.reset(); }
}

void AlsaCapture::run() {
    set_realtime("capture", 55);
    std::vector<uint8_t> buf(PERIOD_FRAMES * frame_bytes());
    uint32_t got = 0;          // frames of the period read so far
    unsigned reopens = 0;
    int64_t last_data_ms = sl::mono_ms();
    // An error other than an overrun (the device gone wrong under us): closed and opened again, 1 s, 2 s, ...
    // 30 s apart, rather than the line-in going dead until the daemon restarts
    auto reopen = [&] {
        if (pcm_) { pcm_->close(); pcm_.reset(); }
        present_.store(false);
        above_ms_ = below_ms_ = 0;
        got = 0;
        for (unsigned wait_s = 1; run_.load(); wait_s = wait_s < 30 ? wait_s * 2 : 30) {
            for (unsigned i = 0; i < wait_s * 10 && run_.load(); i++) std::this_thread::sleep_for(std::chrono::milliseconds(100));
            if (!run_.load()) return;
            if (open_pcm()) {
                LOGI("capture", "open again (%u)", ++reopens);
                last_data_ms = sl::mono_ms();
                return;
            }
        }
    };
    while (run_.load()) {
        if (!pcm_) { reopen(); continue; }
        long r = pcm_->transfer(buf.data() + static_cast<size_t>(got) * frame_bytes(), PERIOD_FRAMES - got);
        if (r > 0) {
            got += static_cast<uint32_t>(r);
            last_data_ms = sl::mono_ms();
            if (got < PERIOD_FRAMES) continue;
            got = 0;
            int64_t now = now_();
            // What the driver holds beyond this period is newer: the period's first sample is that much plus one
            // period older than now, and CAPTURE_LATENCY_US older again at the jack (the converters' own delay)
            long delay = pcm_->delay();
            if (delay < 0) delay = 0;
            int64_t first_us = now - (static_cast<int64_t>(delay) + PERIOD_FRAMES) * 1000000 / RATE - CAPTURE_LATENCY_US;
            on_period(buf.data(), first_us);
            continue;
        }
        if (r == -EAGAIN) {
            const int w = pcm_->wait(100);
            if (w > 0) continue;
            if (w < 0) std::this_thread::sleep_for(std::chrono::milliseconds(10));   // (a failing poll: never a spin)
            if (sl::mono_ms() - last_data_ms < STALL_MS) continue;
            uint32_t n = ++stalls_;
            if (n <= 5 || n % 100 == 0) LOGW("capture", "nothing from the device for %d ms: started again (%u)", STALL_MS, n);
            got = 0;
            last_data_ms = sl::mono_ms();
            if (!recover()) reopen();
            continue;
        }
        if (r == -EINTR) continue;
        if (r == -EPIPE) {           // overrun: the reader fell 160 ms behind
            uint32_t n = ++overruns_;
            if (n <= 5 || n % 100 == 0) LOGW("capture", "overrun %u", n);
            got = 0;
            if (!recover()) reopen();
            continue;
        }
        LOGW("capture", "read: %s", sl::log::err(static_cast<int>(-r)).c_str());
        reopen();
    }
    LOGI("capture", "stopped");
    present_.store(false);
}

void AlsaCapture::on_period(const uint8_t* raw, int64_t capture_us) {
    const size_t n = PERIOD_FRAMES * CHANNELS;
    // each sample against full scale (24-bit: the low 24 bits of a little-endian word, sign-extended)
    auto sample = [&](size_t i) -> double {
        if (bits_ == 16) {
            int16_t v;
            std::memcpy(&v, raw + i * 2, 2);
            return v / 32768.0;
        }
        uint32_t u;
        std::memcpy(&u, raw + i * 4, 4);
        auto v = static_cast<int32_t>(u << 8) >> 8;
        return v / 8388608.0;
    };
    double sum = 0, top = 0;
    for (size_t i = 0; i < n; i++) {
        const double x = sample(i);
        sum += x * x;
        top = std::max(top, std::fabs(x));
    }
    double ms = sum / static_cast<double>(n);
    level_.store(ms > 0 ? static_cast<float>(10.0 * std::log10(ms)) : -120.0f, std::memory_order_relaxed);
    uint32_t period_ms = PERIOD_FRAMES * 1000 / RATE;
    // the peak held for a second; a sample within 0.01 dB of full scale is a clip (the ADC's or the source's)
    const float pk = top > 0 ? static_cast<float>(20.0 * std::log10(top)) : -120.0f;
    peak_age_ms_ += period_ms;
    if (pk >= peak_.load(std::memory_order_relaxed) || peak_age_ms_ >= 1000) {
        peak_.store(pk, std::memory_order_relaxed);
        peak_age_ms_ = 0;
    }
    if (top >= 0.999) {
        clip_hold_ms_.store(2000, std::memory_order_relaxed);
        ++clips_;
    } else if (int h = clip_hold_ms_.load(std::memory_order_relaxed); h > 0) {
        clip_hold_ms_.store(h - static_cast<int>(period_ms), std::memory_order_relaxed);
    }
    if (ms >= threshold_ms_.load(std::memory_order_relaxed)) { above_ms_ += period_ms; below_ms_ = 0; }
    else { below_ms_ += period_ms; above_ms_ = 0; }
    if (!present_.load(std::memory_order_relaxed) && above_ms_ >= PRESENT_HOLD_MS) present_.store(true);
    if (present_.load(std::memory_order_relaxed) && below_ms_ >= absent_hold_ms_.load(std::memory_order_relaxed)) present_.store(false);

    const bool to_source = streaming_.load(std::memory_order_relaxed) && sink_;
    if (!to_source && !monitor_) return;
    const uint8_t* out = raw;
    size_t len = n * 2;
    if (bits_ == 24) {
        packed_.resize(n * 3);
        for (size_t i = 0; i < n; i++) std::memcpy(packed_.data() + i * 3, raw + i * 4, 3);   // (little-endian: the low three)
        out = packed_.data();
        len = packed_.size();
    }
    if (to_source) sink_(out, len, capture_us);
    if (monitor_) monitor_(out, len, capture_us);
}
