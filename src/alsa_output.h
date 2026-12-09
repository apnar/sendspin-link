// sendspin-link: the player role's output, straight to ALSA.
//
// Amazon's audio HAL plays the Link's "speaker" through card 0 PCM 0 (HMDI_PLayback): a 6-channel 24-bit TDM link
// into the CS42526's three stereo DACs, a 32 ms buffer, behind AudioFlinger's mixer (seen on the Link,
// 2026-12-09).  With Amazon's framework not running nothing else plays, so the stream goes there itself:
//   - at the stream's own rate (44.1, 48, 88.2, 96 kHz: PCM 0 ran at each), never resampled; 16 or 24 bits in,
//     S24_LE out, the stereo pair on every DAC pair;
//   - timed by the driver: after each period written, what ALSA still holds ahead of its last frame
//     (SNDRV_PCM_IOCTL_DELAY) is when that frame leaves, plus latency_us below the DMA (the DAC's own delay;
//     not measured yet);
//   - silence between streams keeps the clock running; a format change reopens it.
// Same interface as opensl_output.h, the AudioFlinger path, which stays as a fallback (-o opensl).
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

class AlsaOutput {
public:
    using PlayedFn = std::function<void(uint32_t frames, int64_t finish_us)>;
    AlsaOutput(int64_t latency_us, PlayedFn played) : latency_us_(latency_us), played_(std::move(played)) {}
    ~AlsaOutput();
    AlsaOutput(const AlsaOutput&) = delete;
    AlsaOutput& operator=(const AlsaOutput&) = delete;

    bool configure(uint32_t rate, uint8_t channels, uint8_t bits);
    size_t write(const uint8_t* data, size_t len, uint32_t timeout_ms);
    void clear();
    void set_volume(uint8_t) {}      // the CS42526's own volume (link_hw.h): nothing done to the samples
    void set_muted(bool) {}
    void close();

    static constexpr int CARD = 0, DEVICE = 0, OUT_CHANNELS = 6;

private:
    bool open_pcm();
    void run();
    size_t take(uint8_t* dst, size_t max_bytes);

    int64_t latency_us_;
    PlayedFn played_;

    int fd_ = -1;
    uint32_t rate_ = 0, period_ = 0;
    uint8_t channels_ = 0, bits_ = 0;
    size_t frame_bytes_ = 0;

    std::vector<uint8_t> ring_;
    size_t head_ = 0, tail_ = 0, fill_ = 0;
    std::mutex mu_;
    std::condition_variable room_;

    std::thread thread_;
    std::atomic<bool> run_{false};
};
