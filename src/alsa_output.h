// sendspin-link: the player role's output, straight to ALSA.
//
// Card 0 PCM 0 ("Playback", the HDMI memory interface into the TDM output): 6 channels on three data lines, into
// the CS42526's three stereo DACs (the second line also into the CS8406, the S/PDIF outputs):
//   - at the stream's own rate (44.1 or 48 kHz in the codecs' single-speed mode, 88.2 or 96 kHz in double speed:
//     kernel patch 2002), never resampled;
//     16 or 24 bits in, S24_LE out: AOUT1 (RCA) the pair, through the crossover's optional high-pass; AOUT2
//     (headphones, S/PDIF) the pair as it is; AOUT3 left (the sub out) the crossover's sub, AOUT3 right nothing
//     (no jack) -- crossover.h;
//   - timed by the driver: after each period written, what ALSA still holds ahead of its last frame
//     (SNDRV_PCM_IOCTL_DELAY) is when that frame leaves, plus latency_us below the DMA (the DAC's own delay,
//     options.cpp);
//   - silence between streams keeps the clock running; a format change reopens it;
//   - every frame taken is reported played exactly once, also when it never reaches the DAC (an underrun the retry
//     could not save, a write error, a stall): the library counts it as queued until then;
//   - non-blocking (pcm_io.h): a device that stops taking audio for a second is dropped and prepared again (counted
//     as a stall), and close() never waits on it; the thread runs SCHED_FIFO.
#pragma once

#include "crossover.h"
#include "pcm_io.h"

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

class AlsaOutput {
public:
    using PlayedFn = std::function<void(uint32_t frames, int64_t finish_us)>;
    using ClockFn = std::function<int64_t()>;
    // pcm: the device (default: the kernel's card 0 device 0); now: the clock played times are on (default:
    // sendspin-cpp's) -- both for the tests
    AlsaOutput(int64_t latency_us, PlayedFn played, PcmFactory pcm = {}, ClockFn now = {});
    ~AlsaOutput();
    AlsaOutput(const AlsaOutput&) = delete;
    AlsaOutput& operator=(const AlsaOutput&) = delete;

    bool configure(uint32_t rate, uint8_t channels, uint8_t bits);
    size_t write(const uint8_t* data, size_t len, uint32_t timeout_ms);
    void clear();
    void set_volume(uint8_t) {}      // the CS42526's own volume (link_hw.h): nothing done to the samples
    void set_muted(bool) {}
    void set_bass(const BassConfig& c) { xover_.set(c); }   // any thread
    void set_tone(const ToneConfig& t) { xover_.set_tone(t); }   // any thread
    void set_sub_trim(int halfdb) { xover_.set_trim(halfdb); }   // any thread (dac_volume.h: what AOUT3 cannot give)
    // The headphone / S/PDIF pair's samples (dac_volume.h digital_att): 0 as they are (bit-exact), n > 0 attenuated by
    // n half dB with TPDF dither, -1 silent; changes glide over about 10 ms.  Any thread
    void set_digital_att(int halfdb) { digital_att_.store(halfdb); }
    void close();
    // Frames written and not yet taken by the output's thread (-1: not configured): how far ahead a writer is
    long buffered_frames();

    // Since this object was made: periods the device ran dry before (underruns), and times it stopped taking audio
    uint32_t underruns() const { return underruns_.load(std::memory_order_relaxed); }
    uint32_t stalls() const { return stalls_.load(std::memory_order_relaxed); }

    static constexpr int CARD = 0, DEVICE = 0, OUT_CHANNELS = 6;
    static constexpr uint32_t PERIOD_MS = 10, PERIODS = 4;   // 40 ms in the DMA buffer
    static constexpr int STALL_MS = 1000;

private:
    void run();
    bool write_period(const int32_t* buf, unsigned& write_errors);
    size_t take(uint8_t* dst, size_t max_bytes);

    int64_t latency_us_;
    PlayedFn played_;
    PcmFactory make_pcm_;
    ClockFn now_;

    // configure() and close() one at a time (cfg_mu_; App also gives the output one owner at a time, app.h owner_):
    // these are set by configure() while no output thread runs; frame_bytes_ also read by write() and clear(), so it
    // changes under mu_
    std::mutex cfg_mu_;
    void close_locked();
    std::unique_ptr<PcmIo> pcm_;
    uint32_t rate_ = 0, period_ = 0;
    uint8_t channels_ = 0, bits_ = 0;
    size_t frame_bytes_ = 0;
    std::atomic<uint32_t> underruns_{0}, stalls_{0};
    std::atomic<int> digital_att_{0};

    std::vector<uint8_t> ring_;
    size_t head_ = 0, tail_ = 0, fill_ = 0;
    std::mutex mu_;
    std::condition_variable room_;

    Crossover xover_;
    std::thread thread_;
    std::atomic<bool> run_{false};
};
