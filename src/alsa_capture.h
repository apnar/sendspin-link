// sendspin-link: line-in capture for the source role, straight from ALSA.
//
// Not through Android's AudioRecord: on the Echo Link the audio policy maps no recording source to its Line In
// (attached, but "getDeviceForInputSource() no default device" for every source AudioRecord can name, 2026-12-09);
// stock Fire OS reaches it through Amazon's own routing in the Java framework.  The kernel side is plain: the
// selected input (CS8422: the CS42526's ADC = the RCA jacks, or S/PDIF RX0/RX1) arrives on card 0's PCM device 2
// (MultiMedia1_Capture), 48 kHz stereo; a radio on the RCA input measured -19 dBFS RMS there with tinycap.
//
// Raw ioctls on /dev/snd/pcmC<card>D<device>c (the kernel's own interface: no tinyalsa needed), a reader thread,
// 20 ms periods.  It runs whenever capture is enabled, not only while the server streams: its RMS level drives
// the signal-present report (the server may start a Live Input on it).  While streaming, each period goes to the
// sink with its first sample's capture time on the client's clock.
#pragma once

#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <thread>

class AlsaCapture {
public:
    using SinkFn = std::function<void(const uint8_t* pcm, size_t len, int64_t capture_us)>;

    AlsaCapture(int device, double threshold_dbfs, SinkFn sink) : device_(device), sink_(std::move(sink)) {
        set_threshold(threshold_dbfs);
    }
    ~AlsaCapture() { stop(); }
    AlsaCapture(const AlsaCapture&) = delete;
    AlsaCapture& operator=(const AlsaCapture&) = delete;

    bool start();
    void stop();
    void set_streaming(bool on) { streaming_.store(on, std::memory_order_relaxed); }
    // Settings, any thread: the signal-present threshold, and how long below it before the signal counts as gone
    void set_threshold(double dbfs) { threshold_ms_.store(32768.0 * 32768.0 * std::pow(10.0, dbfs / 10.0)); }
    void set_absent_hold_ms(uint32_t ms) { absent_hold_ms_.store(ms); }
    bool streaming() const { return streaming_.load(std::memory_order_relaxed); }
    bool signal_present() const { return present_.load(std::memory_order_relaxed); }
    float level_dbfs() const { return level_.load(std::memory_order_relaxed); }

    static constexpr uint32_t RATE = 48000;
    static constexpr uint8_t CHANNELS = 2;

private:
    bool open_pcm();
    bool recover();
    void run();
    void on_period(const int16_t* s, int64_t capture_us);

    static constexpr int CARD = 0;
    // The ADC's and the CS8422's (its SRC's) own delay before the samples reach ALSA: the measured round trip
    // (sendspin-link -L, 1.745 ms) less the DAC's 0.3 ms taken in main.cpp; each period's capture time is moved
    // that much earlier, so the source's timestamps say when the sound was at the jack
    static constexpr int64_t CAPTURE_LATENCY_US = 1445;
    static constexpr uint32_t PERIOD_FRAMES = RATE / 50;   // 20 ms
    static constexpr uint32_t PERIODS = 8;                 // 160 ms of slack before an overrun
    static constexpr uint32_t PRESENT_HOLD_MS = 100;       // above the threshold this long: present

    int device_;
    SinkFn sink_;
    std::atomic<double> threshold_ms_{0};          // threshold as a mean square of int16 samples
    std::atomic<uint32_t> absent_hold_ms_{3000};   // below it this long: absent (default: gaps between tracks)

    int fd_ = -1;
    std::thread thread_;
    std::atomic<bool> run_{false};
    std::atomic<bool> streaming_{false};
    std::atomic<bool> present_{false};
    std::atomic<float> level_{-120.0f};
    uint32_t above_ms_ = 0, below_ms_ = 0;
};
