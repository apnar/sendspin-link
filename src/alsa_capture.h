// sendspin-link: line-in capture for the source role, straight from ALSA.
//
// The selected input (CS8422: the CS42526's ADC = the RCA jacks, or S/PDIF RX0/RX1, through its sample rate
// converter) arrives on the "echo-link" card's "Line In Capture" PCM (sendspin-link-run finds its device number),
// 48 kHz stereo, 24-bit (S24_LE in 32-bit words; the low byte carries signal) or 16-bit; a radio on the RCA input
// measures about -19 dBFS RMS there.  Levels are against full scale either way; the source gets 24-bit samples
// packed in three bytes (Sendspin's 24-bit PCM), or 16-bit as they are.
//
// Raw ioctls on /dev/snd/pcmC<card>D<device>c (the kernel's own interface, pcm_io.h: no tinyalsa needed), a reader
// thread at SCHED_FIFO, 20 ms periods, non-blocking: a device that delivers nothing for STALL_MS is started again
// (counted as a stall), and stop() never waits on it.  It runs whenever capture is enabled, not only while the server streams: its RMS level drives
// the signal-present report (the server may start a Live Input on it).  While streaming, each period goes to the
// sink with its first sample's capture time on the client's clock.
#pragma once

#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <thread>
#include <vector>

#include "pcm_io.h"

class AlsaCapture {
public:
    using SinkFn = std::function<void(const uint8_t* pcm, size_t len, int64_t capture_us)>;
    using ClockFn = std::function<int64_t()>;

    // pcm: the device (default: the kernel's card 0, this device); now: the clock capture times are on (default:
    // sendspin-cpp's) -- both for the tests
    AlsaCapture(int device, double threshold_dbfs, SinkFn sink, PcmFactory pcm = {}, ClockFn now = {});
    ~AlsaCapture() { stop(); }
    AlsaCapture(const AlsaCapture&) = delete;
    AlsaCapture& operator=(const AlsaCapture&) = delete;

    void set_bits(int bits) { bits_ = bits == 24 ? 24 : 16; }   // before start()
    // Every period as the source would get it (16-bit, or 24-bit in three bytes), streaming or not: the local monitor
    // (app.cpp).  Before start(); called on the capture thread, so it must not block
    void set_monitor(SinkFn fn) { monitor_ = std::move(fn); }
    int bits() const { return bits_; }
    bool start();
    void stop();
    void set_streaming(bool on) { streaming_.store(on, std::memory_order_relaxed); }
    // Settings, any thread: the signal-present threshold, and how long below it before the signal counts as gone
    void set_threshold(double dbfs) { threshold_ms_.store(std::pow(10.0, dbfs / 10.0)); }
    void set_absent_hold_ms(uint32_t ms) { absent_hold_ms_.store(ms); }
    bool streaming() const { return streaming_.load(std::memory_order_relaxed); }
    bool signal_present() const { return present_.load(std::memory_order_relaxed); }
    float level_dbfs() const { return level_.load(std::memory_order_relaxed); }
    // The highest sample of the last second, dBFS; clipping: a sample at full scale within the last 2 s; clips: periods
    // with one since this object was made
    float peak_dbfs() const { return peak_.load(std::memory_order_relaxed); }
    bool clipping() const { return clip_hold_ms_.load(std::memory_order_relaxed) > 0; }
    uint32_t clips() const { return clips_.load(std::memory_order_relaxed); }
    // Since this object was made: times the reader fell behind (overruns), and times the device delivered nothing
    uint32_t overruns() const { return overruns_.load(std::memory_order_relaxed); }
    uint32_t stalls() const { return stalls_.load(std::memory_order_relaxed); }

    static constexpr uint32_t RATE = 48000;
    static constexpr uint8_t CHANNELS = 2;
    static constexpr int STALL_MS = 2000;

private:
    bool open_pcm();
    bool recover();
    void run();
    void on_period(const uint8_t* raw, int64_t capture_us);
    size_t frame_bytes() const { return bits_ == 24 ? 4u * CHANNELS : 2u * CHANNELS; }

    static constexpr int CARD = 0;
    // The ADC's and the CS8422's (its SRC's) own delay before the samples reach ALSA: the measured round trip
    // (sendspin-link -L, 1.745 ms) less the DAC's 0.3 ms taken in options.cpp; each period's capture time is moved
    // that much earlier, so the source's timestamps say when the sound was at the jack
    static constexpr int64_t CAPTURE_LATENCY_US = 1445;
    static constexpr uint32_t PERIOD_FRAMES = RATE / 50;   // 20 ms
    static constexpr uint32_t PERIODS = 8;                 // 160 ms of slack before an overrun
    static constexpr uint32_t PRESENT_HOLD_MS = 100;       // above the threshold this long: present

    int device_;
    SinkFn sink_, monitor_;
    PcmFactory make_pcm_;
    ClockFn now_;
    int bits_ = 16;
    std::atomic<double> threshold_ms_{0};          // threshold as a mean square, full scale 1
    std::atomic<uint32_t> absent_hold_ms_{3000};   // below it this long: absent (default: gaps between tracks)

    std::unique_ptr<PcmIo> pcm_;
    std::thread thread_;
    std::atomic<bool> run_{false};
    std::atomic<bool> streaming_{false};
    std::atomic<bool> present_{false};
    std::atomic<float> level_{-120.0f};
    std::atomic<uint32_t> overruns_{0}, stalls_{0}, clips_{0};
    std::atomic<float> peak_{-120.0f};
    std::atomic<int> clip_hold_ms_{0};
    uint32_t above_ms_ = 0, below_ms_ = 0, peak_age_ms_ = 0;
    std::vector<uint8_t> packed_;                  // 24-bit samples in three bytes, for the source
};
