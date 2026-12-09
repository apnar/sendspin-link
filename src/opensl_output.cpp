#include "opensl_output.h"

#include "sendspin/client.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>

#define CHECK(x, what)                                                        \
    do {                                                                      \
        if ((x) != SL_RESULT_SUCCESS) {                                       \
            fprintf(stderr, "output: %s failed\n", what);                     \
            close();                                                          \
            return false;                                                     \
        }                                                                     \
    } while (0)

OpenSLOutput::~OpenSLOutput() { close(); }

bool OpenSLOutput::configure(uint32_t rate, uint8_t channels, uint8_t bits) {
    if (bits != 16) {
        fprintf(stderr, "output: %u-bit audio not handled\n", bits);
        return false;
    }
    if (player_obj_ && rate == rate_ && channels == channels_) return true;
    close();

    rate_ = rate;
    channels_ = channels;
    frame_bytes_ = static_cast<size_t>(channels) * 2;
    buf_bytes_ = rate / 1000 * BUF_MS * frame_bytes_;
    for (auto& b : bufs_) b.assign(buf_bytes_, 0);
    {
        std::lock_guard<std::mutex> l(mu_);
        ring_.assign(rate / 1000 * 500 * frame_bytes_, 0);   // 500 ms
        head_ = tail_ = fill_ = 0;
    }

    CHECK(slCreateEngine(&engine_obj_, 0, nullptr, 0, nullptr, nullptr), "slCreateEngine");
    CHECK((*engine_obj_)->Realize(engine_obj_, SL_BOOLEAN_FALSE), "engine Realize");
    CHECK((*engine_obj_)->GetInterface(engine_obj_, SL_IID_ENGINE, &engine_), "engine interface");
    CHECK((*engine_)->CreateOutputMix(engine_, &mix_obj_, 0, nullptr, nullptr), "CreateOutputMix");
    CHECK((*mix_obj_)->Realize(mix_obj_, SL_BOOLEAN_FALSE), "output mix Realize");

    SLDataLocator_AndroidSimpleBufferQueue loc_bq = {SL_DATALOCATOR_ANDROIDSIMPLEBUFFERQUEUE, NBUF};
    SLDataFormat_PCM fmt = {SL_DATAFORMAT_PCM, channels, rate * 1000, SL_PCMSAMPLEFORMAT_FIXED_16,
                            SL_PCMSAMPLEFORMAT_FIXED_16,
                            channels == 2 ? (SL_SPEAKER_FRONT_LEFT | SL_SPEAKER_FRONT_RIGHT) : SL_SPEAKER_FRONT_CENTER,
                            SL_BYTEORDER_LITTLEENDIAN};
    SLDataSource src = {&loc_bq, &fmt};
    SLDataLocator_OutputMix loc_mix = {SL_DATALOCATOR_OUTPUTMIX, mix_obj_};
    SLDataSink snk = {&loc_mix, nullptr};
    const SLInterfaceID ids[] = {SL_IID_ANDROIDSIMPLEBUFFERQUEUE, SL_IID_ANDROIDCONFIGURATION};
    const SLboolean req[] = {SL_BOOLEAN_TRUE, SL_BOOLEAN_TRUE};
    CHECK((*engine_)->CreateAudioPlayer(engine_, &player_obj_, &src, &snk, 2, ids, req), "CreateAudioPlayer");

    SLAndroidConfigurationItf cfg;
    if ((*player_obj_)->GetInterface(player_obj_, SL_IID_ANDROIDCONFIGURATION, &cfg) == SL_RESULT_SUCCESS) {
        SLint32 stream = SL_ANDROID_STREAM_MEDIA;
        (*cfg)->SetConfiguration(cfg, SL_ANDROID_KEY_STREAM_TYPE, &stream, sizeof stream);
    }
    CHECK((*player_obj_)->Realize(player_obj_, SL_BOOLEAN_FALSE), "player Realize");
    CHECK((*player_obj_)->GetInterface(player_obj_, SL_IID_PLAY, &play_), "play interface");
    CHECK((*player_obj_)->GetInterface(player_obj_, SL_IID_ANDROIDSIMPLEBUFFERQUEUE, &bq_), "buffer queue");
    CHECK((*bq_)->RegisterCallback(bq_, bq_callback, this), "RegisterCallback");

    for (int i = 0; i < NBUF; i++) {   // prime with silence; the callback takes over from here
        memset(bufs_[i].data(), 0, buf_bytes_);
        (*bq_)->Enqueue(bq_, bufs_[i].data(), static_cast<SLuint32>(buf_bytes_));
    }
    next_ = 0;
    CHECK((*play_)->SetPlayState(play_, SL_PLAYSTATE_PLAYING), "SetPlayState");
    fprintf(stderr, "output: open, %u Hz, %u ch, %u ms buffers x %d, latency %lld us\n", rate, channels,
            BUF_MS, NBUF, static_cast<long long>(latency_us_));
    return true;
}

void OpenSLOutput::bq_callback(SLAndroidSimpleBufferQueueItf, void* ctx) {
    auto* self = static_cast<OpenSLOutput*>(ctx);
    self->refill(self->next_);
    self->next_ = (self->next_ + 1) % NBUF;
}

void OpenSLOutput::refill(int index) {
    uint8_t* out = bufs_[index].data();
    size_t got;
    {
        std::lock_guard<std::mutex> l(mu_);
        got = std::min(fill_, buf_bytes_);
        got -= got % frame_bytes_;
        size_t first = std::min(got, ring_.size() - tail_);
        memcpy(out, ring_.data() + tail_, first);
        memcpy(out + first, ring_.data(), got - first);
        tail_ = (tail_ + got) % ring_.size();
        fill_ -= got;
    }
    room_.notify_one();
    if (got < buf_bytes_) memset(out + got, 0, buf_bytes_ - got);

    int32_t g = gain_q15_.load(std::memory_order_relaxed);
    if (g < 32767) {
        auto* s = reinterpret_cast<int16_t*>(out);
        for (size_t i = 0; i < got / 2; i++) s[i] = static_cast<int16_t>((static_cast<int32_t>(s[i]) * g) >> 15);
    }
    (*bq_)->Enqueue(bq_, out, static_cast<SLuint32>(buf_bytes_));

    if (got && played_) {
        // This buffer goes in behind the NBUF-1 still queued: its last frame leaves after all of them,
        // itself, and the latency below OpenSL.
        uint32_t frames = static_cast<uint32_t>(got / frame_bytes_);
        int64_t queued_us = static_cast<int64_t>(NBUF - 1) * BUF_MS * 1000;
        int64_t self_us = static_cast<int64_t>(frames) * 1000000 / rate_;
        played_(frames, sendspin::SendspinClient::now_us() + queued_us + self_us + latency_us_);
    }
}

size_t OpenSLOutput::write(const uint8_t* data, size_t len, uint32_t timeout_ms) {
    if (!player_obj_ || !frame_bytes_) return 0;
    std::unique_lock<std::mutex> l(mu_);
    room_.wait_for(l, std::chrono::milliseconds(timeout_ms), [&] { return ring_.size() - fill_ >= frame_bytes_; });
    size_t n = std::min(len, ring_.size() - fill_);
    n -= n % frame_bytes_;
    size_t first = std::min(n, ring_.size() - head_);
    memcpy(ring_.data() + head_, data, first);
    memcpy(ring_.data(), data + first, n - first);
    head_ = (head_ + n) % ring_.size();
    fill_ += n;
    return n;
}

void OpenSLOutput::clear() {
    size_t dropped;
    {
        std::lock_guard<std::mutex> l(mu_);
        dropped = frame_bytes_ ? fill_ / frame_bytes_ : 0;
        head_ = tail_ = fill_ = 0;
    }
    room_.notify_all();
    // Taken but never played: reported played now, or the library keeps counting them as queued
    if (dropped && played_) played_(static_cast<uint32_t>(dropped), sendspin::SendspinClient::now_us());
}

void OpenSLOutput::set_volume(uint8_t v) { volume_ = std::min<uint8_t>(v, 100); update_gain(); }
void OpenSLOutput::set_muted(bool m) { muted_ = m; update_gain(); }

void OpenSLOutput::update_gain() {
    // Perceptual: volume 100 = 0 dB, 50 = -20 dB, 1 = -40 dB (a line out; refine with a measured curve)
    int32_t g = 0;
    if (!muted_ && volume_ > 0) g = volume_ >= 100 ? 32767 : static_cast<int32_t>(32767.0 * std::pow(10.0, (volume_ - 100) * 0.4 / 20.0));
    gain_q15_.store(g, std::memory_order_relaxed);
}

void OpenSLOutput::close() {
    if (player_obj_) { (*player_obj_)->Destroy(player_obj_); player_obj_ = nullptr; play_ = nullptr; bq_ = nullptr; }
    if (mix_obj_) { (*mix_obj_)->Destroy(mix_obj_); mix_obj_ = nullptr; }
    if (engine_obj_) { (*engine_obj_)->Destroy(engine_obj_); engine_obj_ = nullptr; engine_ = nullptr; }
    rate_ = 0;
    channels_ = 0;
    room_.notify_all();
}
