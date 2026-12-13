// sendspin-link: the player role's output, straight to ALSA.
//
// Card 0 PCM 0 ("Playback", the HDMI memory interface into the TDM output): 6 channels on three data lines, into
// the CS42526's three stereo DACs (the second line also into the CS8406, the S/PDIF outputs):
//   - at the stream's own rate (44.1 or 48 kHz: the card runs the codecs in single-speed mode), never resampled;
//     16 or 24 bits in, S24_LE out: AOUT1 (RCA) the pair, through the crossover's optional high-pass; AOUT2
//     (headphones, S/PDIF) the pair as it is; AOUT3 left (the sub out) the crossover's sub, AOUT3 right nothing
//     (no jack) -- crossover.h;
//   - timed by the driver: after each period written, what ALSA still holds ahead of its last frame
//     (SNDRV_PCM_IOCTL_DELAY) is when that frame leaves, plus latency_us below the DMA (the DAC's own delay;
//     not measured yet);
//   - silence between streams keeps the clock running; a format change reopens it.
#pragma once

#include "crossover.h"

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
    void set_bass(const BassConfig& c) { xover_.set(c); }   // any thread
    void set_sub_trim(int halfdb) { xover_.set_trim(halfdb); }   // any thread (dac_volume.h: what AOUT3 cannot give)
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

    Crossover xover_;
    std::thread thread_;
    std::atomic<bool> run_{false};
};
