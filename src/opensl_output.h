// sendspin-link: Android output for the player role.
//
// OpenSL ES AudioPlayer on the media stream, fed from a byte ring that on_audio_output() writes into.
// The buffer-queue callback runs once per finished 10 ms buffer: it refills that buffer from the ring
// (silence when the ring is short) and reports the real frames it took to the library through the
// played callback, stamped with when the last of them will leave the output: now + what is still
// queued ahead of it in OpenSL + the HAL/AudioFlinger latency (latency_us, measured per device).
#pragma once

#include <SLES/OpenSLES.h>
#include <SLES/OpenSLES_Android.h>

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <vector>

class OpenSLOutput {
public:
    using PlayedFn = std::function<void(uint32_t frames, int64_t finish_us)>;

    OpenSLOutput(int64_t latency_us, PlayedFn played) : latency_us_(latency_us), played_(std::move(played)) {}
    ~OpenSLOutput();
    OpenSLOutput(const OpenSLOutput&) = delete;
    OpenSLOutput& operator=(const OpenSLOutput&) = delete;

    // (Re)opens the player for this format if it is not already open in it.  16-bit only.
    bool configure(uint32_t rate, uint8_t channels, uint8_t bits);
    // Blocks up to timeout_ms for room; returns the bytes taken (whole frames).
    size_t write(const uint8_t* data, size_t len, uint32_t timeout_ms);
    void clear();                       // drop what is queued (stream end)
    void set_volume(uint8_t v);         // 0..100, applied in software
    void set_muted(bool m);
    void close();

private:
    static void bq_callback(SLAndroidSimpleBufferQueueItf bq, void* ctx);
    void refill(int index);
    void update_gain();

    static constexpr int NBUF = 4;
    static constexpr uint32_t BUF_MS = 10;

    int64_t latency_us_;
    PlayedFn played_;

    SLObjectItf engine_obj_ = nullptr;
    SLEngineItf engine_ = nullptr;
    SLObjectItf mix_obj_ = nullptr;
    SLObjectItf player_obj_ = nullptr;
    SLPlayItf play_ = nullptr;
    SLAndroidSimpleBufferQueueItf bq_ = nullptr;

    uint32_t rate_ = 0;
    uint8_t channels_ = 0;
    size_t frame_bytes_ = 0;
    size_t buf_bytes_ = 0;
    std::vector<uint8_t> bufs_[NBUF];
    int next_ = 0;

    // ring: written by write(), read by the callback
    std::vector<uint8_t> ring_;
    size_t head_ = 0, tail_ = 0, fill_ = 0;
    std::mutex mu_;
    std::condition_variable room_;

    std::atomic<int32_t> gain_q15_{32767};
    uint8_t volume_ = 100;
    bool muted_ = false;
};
