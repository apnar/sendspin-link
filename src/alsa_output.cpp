// sendspin-link: the player role's output straight to ALSA (alsa_output.h says why and how)
#include "alsa_output.h"
#include "util/clock.h"
#include "util/log.h"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <chrono>
#include <thread>
#include <cstdio>
#include <cstring>

AlsaOutput::AlsaOutput(int64_t latency_us, PlayedFn played, PcmFactory pcm, ClockFn now)
    : latency_us_(latency_us), played_(std::move(played)), make_pcm_(std::move(pcm)), now_(std::move(now)) {
    if (!make_pcm_) {
        make_pcm_ = [] {
            char path[48];
            std::snprintf(path, sizeof path, "/dev/snd/pcmC%dD%dp", CARD, DEVICE);
            return kernel_pcm(path, "output");
        };
    }
    if (!now_) now_ = sl::audio_us;
}

AlsaOutput::~AlsaOutput() { close(); }

bool AlsaOutput::configure(uint32_t rate, uint8_t channels, uint8_t bits) {
    std::lock_guard<std::mutex> g(cfg_mu_);
    if ((bits != 16 && bits != 24 && bits != 32) || channels < 1 || channels > 2 || rate < 8000 || rate > 192000) {
        LOGW("output", "%u Hz %u ch %u-bit audio not handled", rate, channels, bits);
        return false;
    }
    if (layout_ == Layout::WOOFER && rate != WOOFER_RATE) {
        LOGW("output", "%u Hz: the woofer's output takes %u Hz only", rate, WOOFER_RATE);
        return false;
    }
    if (pcm_ && rate == rate_ && channels == channels_ && bits == bits_) return true;
    if (pcm_) {
        // The old format's audio already taken plays out first (integration guide: it counts as queued until
        // reported played); what is still there after a second is reported as played and dropped
        std::unique_lock<std::mutex> l(mu_);
        room_.wait_for(l, std::chrono::seconds(1), [&] { return fill_ == 0; });
    }
    close_locked();
    rate_ = rate;
    channels_ = channels;
    bits_ = bits;
    period_ = rate * PERIOD_MS / 1000;
    auto pcm = make_pcm_();
    PcmConfig c;
    c.rate = rate;
    out_ch_ = layout_ == Layout::WOOFER ? WOOFER_CHANNELS : OUT_CHANNELS;
    c.channels = static_cast<uint32_t>(out_ch_);
    c.sample_bits = 32;
    c.period = period_;
    c.periods = PERIODS;
    c.start_threshold = period_ * 2;   // starts once two periods are in
    if (!pcm || !pcm->open(c)) return false;
    pcm_ = std::move(pcm);
    {
        std::lock_guard<std::mutex> l(mu_);
        frame_bytes_ = static_cast<size_t>(channels) * (bits / 8);
        ring_.assign(static_cast<size_t>(rate) / 2 * frame_bytes_, 0);   // 500 ms
        head_ = tail_ = fill_ = 0;
    }
    run_.store(true);
    thread_ = std::thread([this] { run(); });
    LOGI("output", "ALSA card %d device %d, %u Hz %u-bit in, %u ch S24 out, %u ms x %u, latency %lld us",
                 CARD, DEVICE, rate, bits, out_ch_, PERIOD_MS, PERIODS, static_cast<long long>(latency_us_));
    return true;
}

size_t AlsaOutput::take(uint8_t* dst, size_t max_bytes) {
    size_t got;
    {
        std::lock_guard<std::mutex> l(mu_);
        got = std::min(fill_, max_bytes);
        got -= got % frame_bytes_;
        size_t first = std::min(got, ring_.size() - tail_);
        std::memcpy(dst, ring_.data() + tail_, first);
        std::memcpy(dst + first, ring_.data(), got - first);
        tail_ = (tail_ + got) % ring_.size();
        fill_ -= got;
    }
    room_.notify_all();
    return got;
}

// One period into the device.  Non-blocking: waits for room in steps of 100 ms (so close() is heard), and a device
// that takes nothing for STALL_MS is dropped and prepared again.  An underrun prepares it and writes the same period
// once more, into the fresh buffer.  True when the whole period went in.
bool AlsaOutput::write_period(const int32_t* buf, unsigned& write_errors) {
    uint32_t done = 0;
    bool retried = false;
    int64_t stuck_since = 0;
    while (done < period_ && run_.load()) {
        long r = pcm_->transfer(const_cast<int32_t*>(buf) + static_cast<size_t>(done) * out_ch_, period_ - done);
        if (r > 0) {
            done += static_cast<uint32_t>(r);
            stuck_since = 0;
            continue;
        }
        if (r == -EAGAIN) {
            const int w = pcm_->wait(100);
            if (w > 0) continue;
            // (a failing poll returns at once: a period's sleep, so this real-time thread never spins)
            if (w < 0) std::this_thread::sleep_for(std::chrono::milliseconds(PERIOD_MS));
            const int64_t now = sl::mono_ms();
            if (!stuck_since) { stuck_since = now; continue; }
            if (now - stuck_since < STALL_MS) continue;
            uint32_t n = ++stalls_;
            if (n <= 5 || n % 100 == 0)
                LOGW("output", "the device took nothing for %d ms: dropped and prepared again (%u)", STALL_MS, n);
            pcm_->drop();
            pcm_->prepare();
            return false;
        }
        if (r == -EINTR) continue;
        if (r == -EPIPE) {
            uint32_t n = ++underruns_;
            if (n <= 5 || n % 100 == 0) LOGW("output", "underrun %u", n);
            const bool prepared = pcm_->prepare();
            if (retried || !prepared) {   // (again at once, or no recovery: a period's sleep, never a spin)
                std::this_thread::sleep_for(std::chrono::milliseconds(PERIOD_MS));
                return false;
            }
            retried = true;   // what was in the buffer is gone; this period (the rest of it) goes in again
            continue;
        }
        // a lasting error would otherwise log every period: the first few, then every 500th (~5 s)
        ++write_errors;
        if (write_errors <= 3 || write_errors % 500 == 0)
            LOGW("output", "write: %s (%u)", sl::log::err(static_cast<int>(-r)).c_str(), write_errors);
        std::this_thread::sleep_for(std::chrono::milliseconds(PERIOD_MS));
        return false;
    }
    return done == period_;
}

void AlsaOutput::run() {
    set_realtime("output", 60);
    std::vector<uint8_t> in(period_ * frame_bytes_);
    std::vector<int32_t> out(static_cast<size_t>(period_) * out_ch_);
    const bool woofer = layout_ == Layout::WOOFER;
    // a woofer's mute and volume, gliding like the digital pair's gain: from where they stand (a first write before
    // this thread's first look would otherwise play at unity for the glide's length)
    const int att0 = digital_att_.load();
    double mg = muted_.load() ? 0.0 : att0 < 0 ? 0.0 : att0 == 0 ? 1.0 : std::pow(10.0, -att0 / 40.0);
    unsigned write_errors = 0;
    // The digital pair's gain (set_digital_att): a one-pole glide to the target, 2 ms time constant
    double dg = 1.0;
    const double dk = 1.0 - std::exp(-1.0 / (0.002 * rate_));
    uint32_t rng = 0x9e3779b9u;
    auto noise = [&rng] {   // uniform in [0, 1) (xorshift32)
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        return (rng >> 8) * (1.0 / 16777216.0);
    };
    while (run_.load()) {
        const int att = digital_att_.load(std::memory_order_relaxed);
        const double dt = att < 0 ? 0.0 : att == 0 ? 1.0 : std::pow(10.0, -att / 40.0);
        const bool exact = dt == 1.0 && std::fabs(dg - 1.0) < 1e-9;
        const double mt = muted_.load(std::memory_order_relaxed) ? 0.0 : 1.0;
        size_t got = take(in.data(), in.size());
        uint32_t frames = static_cast<uint32_t>(got / frame_bytes_);
        // To S24_LE (low 24 bits of a 32-bit word): the RCA pair through the crossover, the headphone / S/PDIF pair
        // as it is, the sub out's channel from the crossover (the filters also run through the silence, so they
        // settle as an analog filter would)
        xover_.prepare(rate_);
        for (uint32_t f = 0; f < period_; f++) {
            int32_t s[2] = {0, 0};
            if (f < frames) {
                for (int c = 0; c < channels_; c++) {
                    const uint8_t* p = in.data() + f * frame_bytes_ + c * (bits_ / 8);
                    int32_t v;
                    if (bits_ == 16) v = static_cast<int16_t>(p[0] | p[1] << 8) * 256;
                    else if (bits_ == 24) v = static_cast<int32_t>(static_cast<uint32_t>(p[0] | p[1] << 8 | p[2] << 16) << 8) >> 8;
                    else v = static_cast<int32_t>(p[0] | p[1] << 8 | p[2] << 16 | static_cast<uint32_t>(p[3]) << 24) >> 8;
                    s[c] = v;
                }
                if (channels_ == 1) s[1] = s[0];
            }
            int32_t ml = s[0], mr = s[1], sub = 0;
            xover_.run(ml, mr, sub);
            if (woofer) {   // both channels the sub (the codec's line out takes the left), at the volume
                const double tw = mt * dt;   // set_digital_att: the woofer's volume (dac_volume.h woofer)
                mg += (tw - mg) * dk;
                if (std::fabs(mg - tw) < 1e-7) mg = tw;
                const int32_t w = mg == 1.0 ? sub : static_cast<int32_t>(std::lround(sub * mg));
                out[f * 2] = w;
                out[f * 2 + 1] = w;
                continue;
            }
            int32_t* o = &out[f * OUT_CHANNELS];
            o[0] = ml; o[1] = mr;       // AOUT1: RCA
            if (exact) {
                dg = 1.0;
                o[2] = s[0]; o[3] = s[1];   // AOUT2: headphones, S/PDIF, as they are
            } else {
                dg += (dt - dg) * dk;
                if (std::fabs(dg - dt) < 1e-7) dg = dt;   // arrived: silence is exact zeros, unity bit-exact again
                for (int c = 0; c < 2; c++) {
                    // TPDF dither, 1 LSB; digital silence stays exact zeros (receivers mute on it)
                    // (noise() - noise(): two independent draws, the triangular distribution, not zero)
                    const double v = s[c] == 0 ? 0.0 : s[c] * dg + (dg > 0 ? noise() - noise() : 0.0);   // NOLINT(misc-redundant-expression)
                    o[2 + c] = static_cast<int32_t>(std::clamp(std::lround(v), -8388608L, 8388607L));
                }
            }
            o[4] = sub; o[5] = 0;       // AOUT3: the sub out, and a channel with no jack
        }
        bool ok = write_period(out.data(), write_errors);
        if (ok && write_errors) { LOGW("output", "writing again after %u errors", write_errors); write_errors = 0; }
        if (!frames || !played_) continue;
        if (!ok) {   // never reaches the DAC: played as far as the library is concerned, now
            played_(frames, now_());
            continue;
        }
        // The period's real frames come first, its silence after them: their last leaves when everything ALSA
        // holds now, less that silence, has gone out
        long delay = pcm_->delay();
        if (delay < 0) delay = static_cast<long>(period_) * 2;
        int64_t ahead = static_cast<int64_t>(delay) - static_cast<int64_t>(period_ - frames);
        if (ahead < 0) ahead = 0;
        played_(frames, now_() + ahead * 1000000 / rate_ + latency_us_);
    }
}

long AlsaOutput::buffered_frames() {
    std::lock_guard<std::mutex> l(mu_);
    return frame_bytes_ ? static_cast<long>(fill_ / frame_bytes_) : -1;
}

size_t AlsaOutput::write(const uint8_t* data, size_t len, uint32_t timeout_ms) {
    std::unique_lock<std::mutex> l(mu_);
    if (!frame_bytes_) return 0;
    room_.wait_for(l, std::chrono::milliseconds(timeout_ms), [&] { return ring_.size() - fill_ >= frame_bytes_; });
    if (!frame_bytes_) return 0;   // closed while it waited (the lock is let go in the wait)
    size_t n = std::min(len, ring_.size() - fill_);
    n -= n % frame_bytes_;
    size_t first = std::min(n, ring_.size() - head_);
    std::memcpy(ring_.data() + head_, data, first);
    std::memcpy(ring_.data(), data + first, n - first);
    head_ = (head_ + n) % ring_.size();
    fill_ += n;
    return n;
}

void AlsaOutput::clear() {
    size_t dropped;
    {
        std::lock_guard<std::mutex> l(mu_);
        dropped = frame_bytes_ ? fill_ / frame_bytes_ : 0;
        head_ = tail_ = fill_ = 0;
    }
    room_.notify_all();
    // Taken but never played: reported played now, or the library keeps counting them as queued
    if (dropped && played_) played_(static_cast<uint32_t>(dropped), now_());
}

void AlsaOutput::close() {
    std::lock_guard<std::mutex> g(cfg_mu_);
    close_locked();
}

void AlsaOutput::close_locked() {
    clear();
    run_.store(false);
    room_.notify_all();
    if (thread_.joinable()) thread_.join();
    {
        std::lock_guard<std::mutex> l(mu_);
        frame_bytes_ = 0;   // write() takes nothing until the next configure()
    }
    if (pcm_) {
        pcm_->close();
        pcm_.reset();
    }
}
