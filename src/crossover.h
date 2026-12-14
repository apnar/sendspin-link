// sendspin-link: bass management for the sub out, done on the samples before they reach the DAC.
//
// The Link's SUB OUT jack is the CS42526's AOUT3 left channel (TDM channel 5).  Amazon's software fed it from a
// "Crossover" and "MonoGen" stage in its audio library (libasp.so: 4th-order low-pass and high-pass filters, a
// crossover frequency, a sub level); this is the same idea:
//   - sub:   (L + R) / 2, through a 4th-order Linkwitz-Riley low-pass (two Butterworth biquads in a row) at the
//            crossover frequency, or unfiltered ("full": the sub's own filter does it), with the polarity; nothing
//            when off
//   - mains: the RCA outputs (AOUT1), optionally (with the sub on) through the matching Linkwitz-Riley high-pass, so
//            the two sum flat and in phase at the crossover
// The headphones and the S/PDIF outputs (AOUT2) always get the stream as it is.  The filters run sample by sample,
// with no buffering, so the timing the player reports is unchanged.  The sub can be delayed (0-10 ms), to line it up
// with mains nearer the listener: only the sub's own samples wait.
//
// Headroom: a filter raises the peaks of some signals above the input's (a high-pass on a loud, bass-heavy master
// by 2-3 dB, the low-pass's overshoot on a sharp bass note by about 1 dB), and the samples are clipped at full scale
// before the DAC's volume.  So both filtered paths are 3 dB down here (PAD_DB), and the DAC makes it up: the
// player's 100 % is 3 dB below the DAC's full scale, so there is room for it (dac_volume.h).  The sub
// level is the DAC's too, as far as AOUT3 can go; what it cannot (a high level near full volume) comes back here as
// a digital gain (set_trim), and only that can still clip.
//
// Changes glide (about 10 ms): no filter state is reset but on a rate change, and all the filters run all the time,
// so a mode switch does not start one from silence; a level, polarity or mode step is a short fade, not a click.
#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>

struct BassConfig {
    enum Sub : uint8_t { OFF, LOWPASS, FULL };
    Sub sub = LOWPASS;
    int crossover_hz = 80;   // 40..200
    int level_db = 0;        // -12..+12, the sub against the mains (AOUT3's volume, dac_volume.h; set_trim beyond)
    bool invert = false;     // the sub's polarity
    bool mains_highpass = false;
    int delay_ms = 0;        // 0..10, the sub's delay
    bool operator==(const BassConfig& o) const {
        return sub == o.sub && crossover_hz == o.crossover_hz && level_db == o.level_db && invert == o.invert &&
               mains_highpass == o.mains_highpass && delay_ms == o.delay_ms;
    }
    bool operator!=(const BassConfig& o) const { return !(*this == o); }
    bool highpass_on() const { return mains_highpass && sub != OFF; }   // (with the sub off: nothing takes the bass)
    static constexpr int PAD_DB = 3;   // both filtered paths, made up in the DAC
};

// A second-order section (RBJ's cookbook, Butterworth Q), direct form I in double: at 40 Hz and 48 kHz the poles sit
// close to 1, where single precision would add audible noise
class Biquad {
public:
    void lowpass(double fc, double fs) { set(fc, fs, false); }
    void highpass(double fc, double fs) { set(fc, fs, true); }
    void reset() { x1_ = x2_ = y1_ = y2_ = 0; }
    double run(double x) {
        double y = b0_ * x + b1_ * x1_ + b2_ * x2_ - a1_ * y1_ - a2_ * y2_;
        x2_ = x1_; x1_ = x;
        y2_ = y1_; y1_ = std::fabs(y) < 1e-20 ? 0.0 : y;   // no denormals in the feedback once the input stops
        return y;
    }

private:
    void set(double fc, double fs, bool high) {
        const double w = 2.0 * M_PI * fc / fs, c = std::cos(w), alpha = std::sin(w) / (2.0 * M_SQRT1_2);
        const double a0 = 1.0 + alpha;
        if (high) { b0_ = (1.0 + c) / 2.0; b1_ = -(1.0 + c); }
        else      { b0_ = (1.0 - c) / 2.0; b1_ = 1.0 - c; }
        b2_ = b0_;
        b0_ /= a0; b1_ /= a0; b2_ /= a0;
        a1_ = -2.0 * c / a0;
        a2_ = (1.0 - alpha) / a0;
    }
    double b0_ = 1, b1_ = 0, b2_ = 0, a1_ = 0, a2_ = 0;
    double x1_ = 0, x2_ = 0, y1_ = 0, y2_ = 0;
};

// Linkwitz-Riley, 4th order: two identical Butterworth sections
class LR4 {
public:
    void lowpass(double fc, double fs) { a_.lowpass(fc, fs); b_.lowpass(fc, fs); }
    void highpass(double fc, double fs) { a_.highpass(fc, fs); b_.highpass(fc, fs); }
    void reset() { a_.reset(); b_.reset(); }
    double run(double x) { return b_.run(a_.run(x)); }

private:
    Biquad a_, b_;
};

class Crossover {
public:
    // From any thread; the audio thread picks them up at its next block
    void set(const BassConfig& c) { packed_.store(pack(c)); }
    // The sub's digital gain beyond the pad, in 0.5 dB steps: what AOUT3's volume could not give (dac_volume.h)
    void set_trim(int halfdb) { trim_.store(halfdb < 0 ? 0 : halfdb > 60 ? 60 : halfdb); }

    // The audio thread: before each block, with the stream's rate
    void prepare(uint32_t rate) {
        const uint32_t p = packed_.load();
        const int trim = trim_.load();
        if (p == applied_ && rate == rate_ && trim == trim_applied_) return;
        const BassConfig c = unpack(p);
        if (rate != rate_ || c.crossover_hz != cfg_.crossover_hz || applied_ == 0) {
            sub_lp_.lowpass(c.crossover_hz, rate);
            main_hp_[0].highpass(c.crossover_hz, rate);
            main_hp_[1].highpass(c.crossover_hz, rate);
        }
        if (rate != rate_) {
            sub_lp_.reset(); main_hp_[0].reset(); main_hp_[1].reset();
            k_ = 1.0 - std::exp(-1.0 / (0.002 * rate));   // a one-pole glide: 2 ms time constant, ~10 ms to settle
        }
        cfg_ = c;
        applied_ = p;
        rate_ = rate;
        trim_applied_ = trim;
        pad_ = std::pow(10.0, -BassConfig::PAD_DB / 20.0);
        sub_t_ = c.sub == BassConfig::OFF ? 0.0 : pad_ * std::pow(10.0, trim / 40.0) * (c.invert ? -1.0 : 1.0);
        lp_t_ = c.sub == BassConfig::FULL ? 0.0 : 1.0;
        hp_t_ = c.highpass_on() ? 1.0 : 0.0;
        delay_n_ = std::min<uint32_t>(static_cast<uint32_t>(c.delay_ms) * rate / 1000, DELAY_MAX - 1);
    }
    // One frame, 24-bit samples in an int32: the mains (RCA) pair in place, and the sub's sample
    void run(int32_t& l, int32_t& r, int32_t& sub) {
        const double m = (static_cast<double>(l) + r) * 0.5;
        const double lp = sub_lp_.run(m), hl = main_hp_[0].run(l), hr = main_hp_[1].run(r);
        sub_g_ = glide(sub_g_, sub_t_);
        lp_m_ = glide(lp_m_, lp_t_);
        hp_m_ = glide(hp_m_, hp_t_);
        sub = sub_g_ == 0.0 ? 0 : clamp(sub_g_ * (lp_m_ * lp + (1.0 - lp_m_) * m));
        if (delay_n_) {   // (the line keeps running at 0 ms too: no old samples come back when a delay is set again)
            delay_[pos_] = sub;
            sub = delay_[(pos_ + DELAY_MAX - delay_n_) % DELAY_MAX];
        } else {
            delay_[pos_] = sub;
        }
        pos_ = (pos_ + 1) % DELAY_MAX;
        if (hp_m_ != 0.0) {
            l = clamp((1.0 - hp_m_) * l + hp_m_ * pad_ * hl);
            r = clamp((1.0 - hp_m_) * r + hp_m_ * pad_ * hr);
        }
    }

private:
    double glide(double v, double t) const {
        v += (t - v) * k_;
        return std::fabs(t - v) < 1e-6 ? t : v;
    }
    static int32_t clamp(double v) {
        constexpr double MAX = 8388607.0, MIN = -8388608.0;
        return static_cast<int32_t>(std::lrint(v > MAX ? MAX : v < MIN ? MIN : v));
    }
    static uint32_t pack(const BassConfig& c) {
        return static_cast<uint32_t>(c.sub) | static_cast<uint32_t>(c.crossover_hz & 0xfff) << 2 |
               static_cast<uint32_t>((c.level_db + 64) & 0x7f) << 14 | (c.invert ? 1u << 21 : 0) |
               (c.mains_highpass ? 1u << 22 : 0) | static_cast<uint32_t>(c.delay_ms & 0xf) << 23 | 1u << 31;
    }
    static BassConfig unpack(uint32_t p) {
        BassConfig c;
        c.sub = static_cast<BassConfig::Sub>(p & 3);
        c.crossover_hz = static_cast<int>(p >> 2 & 0xfff);
        c.level_db = static_cast<int>(p >> 14 & 0x7f) - 64;
        c.invert = p >> 21 & 1;
        c.mains_highpass = p >> 22 & 1;
        c.delay_ms = static_cast<int>(p >> 23 & 0xf);
        return c;
    }

    std::atomic<uint32_t> packed_{pack(BassConfig{})};
    std::atomic<int> trim_{0};
    uint32_t applied_ = 0, rate_ = 0;
    int trim_applied_ = -1;
    BassConfig cfg_;
    double k_ = 1.0;                                       // the glide's step (1: at once, before a rate is known)
    double pad_ = 1, sub_t_ = 0, lp_t_ = 1, hp_t_ = 0;     // targets
    double sub_g_ = 0, lp_m_ = 1, hp_m_ = 0;               // where the glides are
    LR4 sub_lp_, main_hp_[2];
    static constexpr uint32_t DELAY_MAX = 2048;           // 10 ms at up to 192 kHz
    int32_t delay_[DELAY_MAX] = {};
    uint32_t pos_ = 0, delay_n_ = 0;
};
