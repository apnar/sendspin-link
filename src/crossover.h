// sendspin-link: bass management for the sub out, done on the samples before they reach the DAC.
//
// The Link's SUB OUT jack is the CS42526's AOUT3 left channel (TDM channel 5).  Amazon's software fed it from a
// "Crossover" and "MonoGen" stage in its audio library (libasp.so: 4th-order low-pass and high-pass filters, a
// crossover frequency, a sub level); this is the same idea:
//   - sub:   (L + R) / 2, through a 4th-order Linkwitz-Riley low-pass (two Butterworth biquads in a row) at the
//            crossover frequency, or unfiltered ("full": the sub's own filter does it), times the sub level and the
//            polarity; nothing when off
//   - mains: the RCA outputs (AOUT1), optionally through the matching Linkwitz-Riley high-pass, so the two sum flat
//            and in phase at the crossover
// The headphones and the S/PDIF outputs (AOUT2) always get the stream as it is.  The filters run sample by sample,
// with no buffering, so the timing the player reports is unchanged.
#pragma once

#include <atomic>
#include <cmath>
#include <cstdint>

struct BassConfig {
    enum Sub : uint8_t { OFF, LOWPASS, FULL };
    Sub sub = LOWPASS;
    int crossover_hz = 80;   // 40..200
    int level_db = 0;        // -12..+12, the sub against the mains
    bool invert = false;     // the sub's polarity
    bool mains_highpass = false;
    bool operator==(const BassConfig& o) const {
        return sub == o.sub && crossover_hz == o.crossover_hz && level_db == o.level_db && invert == o.invert &&
               mains_highpass == o.mains_highpass;
    }
    bool operator!=(const BassConfig& o) const { return !(*this == o); }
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
    // From any thread; the audio thread picks it up at its next block
    void set(const BassConfig& c) {
        packed_.store(pack(c));
    }
    // The audio thread: before each block, with the stream's rate
    void prepare(uint32_t rate) {
        uint32_t p = packed_.load();
        if (p == applied_ && rate == rate_) return;
        BassConfig c = unpack(p);
        bool reset = c.sub != cfg_.sub || c.mains_highpass != cfg_.mains_highpass || rate != rate_;
        cfg_ = c;
        applied_ = p;
        rate_ = rate;
        sub_lp_.lowpass(c.crossover_hz, rate);
        main_hp_[0].highpass(c.crossover_hz, rate);
        main_hp_[1].highpass(c.crossover_hz, rate);
        gain_ = std::pow(10.0, c.level_db / 20.0) * (c.invert ? -1.0 : 1.0);
        if (reset) { sub_lp_.reset(); main_hp_[0].reset(); main_hp_[1].reset(); }
    }
    // One frame, 24-bit samples in an int32: the mains (RCA) pair in place, and the sub's sample
    void run(int32_t& l, int32_t& r, int32_t& sub) {
        if (cfg_.sub == BassConfig::OFF) { sub = 0; return; }
        double m = (static_cast<double>(l) + r) * 0.5;
        if (cfg_.sub == BassConfig::LOWPASS) m = sub_lp_.run(m);
        sub = clamp(m * gain_);
        if (cfg_.mains_highpass) {
            l = clamp(main_hp_[0].run(l));
            r = clamp(main_hp_[1].run(r));
        }
    }

private:
    static int32_t clamp(double v) {
        constexpr double MAX = 8388607.0, MIN = -8388608.0;
        return static_cast<int32_t>(std::lrint(v > MAX ? MAX : v < MIN ? MIN : v));
    }
    static uint32_t pack(const BassConfig& c) {
        return static_cast<uint32_t>(c.sub) | static_cast<uint32_t>(c.crossover_hz & 0xfff) << 2 |
               static_cast<uint32_t>((c.level_db + 64) & 0x7f) << 14 | (c.invert ? 1u << 21 : 0) |
               (c.mains_highpass ? 1u << 22 : 0) | 1u << 31;
    }
    static BassConfig unpack(uint32_t p) {
        BassConfig c;
        c.sub = static_cast<BassConfig::Sub>(p & 3);
        c.crossover_hz = static_cast<int>(p >> 2 & 0xfff);
        c.level_db = static_cast<int>(p >> 14 & 0x7f) - 64;
        c.invert = p >> 21 & 1;
        c.mains_highpass = p >> 22 & 1;
        return c;
    }

    std::atomic<uint32_t> packed_{pack(BassConfig{})};
    uint32_t applied_ = 0, rate_ = 0;
    BassConfig cfg_;
    double gain_ = 1.0;
    LR4 sub_lp_, main_hp_[2];
};
