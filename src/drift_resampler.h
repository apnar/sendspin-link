// sendspin-link: a resampler for clock drift, for the Bluetooth audio (bt_audio.h).  The phone sends at its own
// clock's 44.1 or 48 kHz, the DAC plays at its own: a few hundred ppm apart, which would empty or overflow any buffer
// in time.  This plays the stream at a rate a hair off its own (the ratio: this class takes up to +-0.5 %; the feeder keeps it within +-0.3 %), from what the
// buffer holds.
//
// Windowed sinc, 32 taps (Kaiser, beta 8), 256 phases interpolated between: at a ratio of exactly 1 and a whole
// position it passes the samples through unchanged; off it, flat to about 20 kHz at 44.1 kHz.  Stereo, int16 in,
// int16 out.  Pure (tests/bt_proto_test.cpp).
//
// It also converts a rate where the output takes only one (the Echo Sub's 48 kHz, alsa_output.h device_rate): the
// nominal ratio (set_nominal, 44.1 into 48 kHz: 0.91875), the drift's ratio on top of it.  Upsampling only (a
// nominal below 1 or at it): the filter's cut-off is the input's Nyquist, which is all a step up needs.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

class DriftResampler {
public:
    static constexpr int TAPS = 32, PHASES = 256;
    static constexpr double MAX_DEVIATION = 0.005;

    DriftResampler() {
        // h[p][t]: the tap t (sample n = t - TAPS/2 + 1 around the position) at the fraction p / PHASES
        for (int p = 0; p <= PHASES; p++) {
            const double frac = static_cast<double>(p) / PHASES;
            double sum = 0;
            for (int t = 0; t < TAPS; t++) {
                const double x = t + 1.0 - TAPS / 2.0 - frac;   // distance from the sample to the position
                const double w = kaiser(x / (TAPS / 2.0), 8.0);
                const double s = x == 0 ? 1.0 : std::sin(M_PI * x) / (M_PI * x);
                table_[p][t] = static_cast<float>(s * w);
                sum += s * w;
            }
            for (int t = 0; t < TAPS; t++) table_[p][t] = static_cast<float>(table_[p][t] / sum);   // unity gain
        }
        reset();
    }

    // Input frames per output frame: above 1 plays faster (the buffer drains), below slower
    void set_ratio(double r) { step_ = nominal_ * std::clamp(r, 1.0 - MAX_DEVIATION, 1.0 + MAX_DEVIATION); }
    double ratio() const { return step_; }
    // Input frames per output frame before the drift (input rate / output rate; 1: the same rate).  Then reset()
    void set_nominal(double n) { nominal_ = std::clamp(n, 0.25, 1.0); }

    void reset() {
        hist_.assign(static_cast<size_t>(TAPS) * 2, 0);
        pos_ = TAPS / 2.0 - 1;   // the newest whole sample the filter can center on, with the history all silence
        step_ = nominal_;
    }

    // Takes all of in (frames stereo frames), writes what it can make of it to out (room for out_max frames, at
    // least frames x 1.01 + 2 to be sure of room); returns the frames written
    size_t process(const int16_t* in, size_t frames, int16_t* out, size_t out_max) {
        hist_.insert(hist_.end(), in, in + frames * 2);
        const size_t have = hist_.size() / 2;
        size_t made = 0;
        // a position needs TAPS/2 samples after its integer part
        while (made < out_max) {
            const auto base = static_cast<size_t>(pos_);
            if (base + TAPS / 2 >= have) break;
            const double frac = pos_ - static_cast<double>(base);
            const double fp = frac * PHASES;
            const auto pi = static_cast<int>(fp);
            const auto mix = static_cast<float>(fp - pi);
            const float* h0 = table_[pi].data();
            const float* h1 = table_[pi + 1].data();
            float l = 0, r = 0;
            const int16_t* s = hist_.data() + (base + 1 - TAPS / 2) * 2;
            for (int t = 0; t < TAPS; t++) {
                const float h = h0[t] + (h1[t] - h0[t]) * mix;
                l += h * s[2 * t];
                r += h * s[2 * t + 1];
            }
            out[2 * made] = clip(l);
            out[2 * made + 1] = clip(r);
            made++;
            pos_ += step_;
        }
        // drop what no position needs any more (keep TAPS frames before the position)
        const auto keep_from = static_cast<size_t>(std::max(0.0, std::floor(pos_) - TAPS));
        if (keep_from > 0) {
            hist_.erase(hist_.begin(), hist_.begin() + static_cast<std::ptrdiff_t>(keep_from * 2));
            pos_ -= static_cast<double>(keep_from);
        }
        return made;
    }

private:
    static double bessel_i0(double x) {
        double sum = 1, term = 1;
        for (int k = 1; k < 30; k++) {
            term *= (x / (2 * k)) * (x / (2 * k));
            sum += term;
        }
        return sum;
    }
    static double kaiser(double x, double beta) {
        if (x < -1 || x > 1) return 0;
        return bessel_i0(beta * std::sqrt(1 - x * x)) / bessel_i0(beta);
    }
    static int16_t clip(float v) { return static_cast<int16_t>(std::clamp(std::lround(v), -32768L, 32767L)); }

    std::array<std::array<float, TAPS>, PHASES + 1> table_{};
    std::vector<int16_t> hist_;
    double pos_ = 0, step_ = 1.0, nominal_ = 1.0;
};
