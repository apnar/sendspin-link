// The sub out's crossover (crossover.h), on the host: the sum flat with the DAC's make-up, the sub silent when off,
// the headroom on a loud bass-heavy signal, and no step when a mode changes.  Build: fuzz/CMakeLists.txt.
#include "crossover.h"

#include <cmath>
#include <cstdio>
#include <vector>

static int failed = 0;
#define CHECK(c, ...) do { if (!(c)) { std::printf("FAIL %s:%d: ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); failed++; } } while (0)

static constexpr double FS = 8388607.0, PAD = 0.7079457843841379;   // 24-bit full scale; -3 dB

// sub + mains, both made up by the DAC's 3 dB, against the input: the peak gain over the last half of 2 s of a sine
static double sum_gain(int fc, double f, uint32_t rate) {
    Crossover x;
    BassConfig c;
    c.crossover_hz = fc;
    c.mains_highpass = true;
    x.set(c);
    x.prepare(rate);
    double peak = 0;
    const int n = static_cast<int>(rate) * 2;
    for (int i = 0; i < n; i++) {
        int32_t s = static_cast<int32_t>(0.25 * FS * std::sin(2 * M_PI * f * i / rate)), l = s, r = s, sub = 0;
        x.run(l, r, sub);
        if (i > n / 2) peak = std::fmax(peak, std::fabs((l + static_cast<double>(sub)) / PAD));
    }
    return 20 * std::log10(peak / (0.25 * FS));
}

int main() {
    for (uint32_t rate : {44100u, 48000u})
        for (int fc : {40, 80, 200})
            for (double f : {20.0, fc * 0.5, double(fc), fc * 2.0, 1000.0, 10000.0}) {
                double g = sum_gain(fc, f, rate);
                CHECK(std::fabs(g) < 0.05, "sum at %g Hz, crossover %d, %u Hz: %+.3f dB", f, fc, rate, g);
            }

    {   // off: the sub exactly silent once the glide is over, the mains untouched (the high-pass needs the sub on)
        Crossover x;
        BassConfig c;
        c.sub = BassConfig::OFF;
        c.mains_highpass = true;
        x.set(c);
        x.prepare(48000);
        int32_t last = 1, changed = 0;
        for (int i = 0; i < 48000; i++) {
            int32_t s = static_cast<int32_t>(0.5 * FS * std::sin(2 * M_PI * 50 * i / 48000.0)), l = s, r = s, sub = 0;
            x.run(l, r, sub);
            if (l != s || r != s) changed++;
            last = sub;
        }
        CHECK(last == 0, "sub off: %d", last);
        CHECK(changed == 0, "sub off: the mains changed %d times", changed);
    }

    {   // headroom: loud, clipped masters.  Without the pad the mains clip on bass above the crossover with mids on
        // top, and the sub on a square-ish bass below it (the low-pass's overshoot)
        auto worst = [](double fb, double mid) {
            Crossover x;
            BassConfig c;
            c.mains_highpass = true;
            x.set(c);
            x.prepare(48000);
            int clipped = 0;
            for (int i = 0; i < 96000; i++) {
                double b = std::fmax(-1.0, std::fmin(1.0, 2.0 * std::sin(2 * M_PI * fb * i / 48000.0)));
                double v = std::fmax(-1.0, std::fmin(1.0, (1.0 - mid) * b + mid * std::sin(2 * M_PI * 1000 * i / 48000.0))) * 0.98;
                int32_t s = static_cast<int32_t>(v * FS), l = s, r = s, sub = 0;
                x.run(l, r, sub);
                if (i > 4800 && (std::abs(l) >= 8388607 || std::abs(sub) >= 8388607)) clipped++;
            }
            return clipped;
        };
        int a = worst(150, 0.25), b = worst(50, 0.0);
        CHECK(a == 0, "150 Hz bass with mids: %d samples clipped", a);
        CHECK(b == 0, "50 Hz bass: %d samples clipped", b);
    }

    {   // a mode change glides: no sample-to-sample step larger than the signal's own
        Crossover x;
        BassConfig c;
        x.set(c);
        x.prepare(48000);
        double worst = 0;
        int32_t prev = 0;
        for (int i = 0; i < 48000; i++) {
            if (i == 24000) { c.sub = BassConfig::FULL; c.invert = true; x.set(c); x.prepare(48000); }
            int32_t s = static_cast<int32_t>(0.5 * FS * std::sin(2 * M_PI * 60 * i / 48000.0)), l = s, r = s, sub = 0;
            x.run(l, r, sub);
            if (i > 100) worst = std::fmax(worst, std::fabs(static_cast<double>(sub) - prev));
            prev = sub;
        }
        // a 60 Hz sine at half scale moves at most 0.5 * FS * 2 pi 60 / 48000 a sample (~33 k); a cut would be ~6 M
        CHECK(worst < 0.5 * FS * 2 * M_PI * 60 / 48000 * 4, "a step of %.0f at the mode change", worst);
    }

    {   // the trim: AOUT3's shortfall given digitally, 0.5 dB a step
        Crossover x;
        BassConfig c;
        c.sub = BassConfig::FULL;
        x.set(c);
        x.set_trim(12);   // +6 dB
        x.prepare(48000);
        int32_t l = 0, r = 0, sub = 0;
        for (int i = 0; i < 4800; i++) { l = r = 100000; x.run(l, r, sub); }
        double g = 20 * std::log10(sub / 100000.0);
        CHECK(std::fabs(g - 3.0) < 0.01, "trim +6 dB with the 3 dB pad: %+.3f dB", g);
    }

    {   // the sub's delay: an impulse comes out that many samples later on the sub, the mains untouched
        Crossover x;
        BassConfig c;
        c.sub = BassConfig::FULL;
        c.delay_ms = 5;
        x.set(c);
        x.prepare(48000);
        int at = -1, mains_at = -1;
        for (int i = 0; i < 1000; i++) {
            int32_t l = i == 10 ? 1000000 : 0, r = l, sub = 0;
            x.run(l, r, sub);
            if (sub != 0 && at < 0) at = i;
            if (l != 0 && mains_at < 0) mains_at = i;
        }
        CHECK(at == 10 + 240, "sub 5 ms (240 samples) later: at %d", at);
        CHECK(mains_at == 10, "the mains not delayed: at %d", mains_at);
        // a change of delay crossfades over 10 ms: on a slow ramp (100 a sample) the 5 ms tap is 24000 behind, which a
        // switch at once would show as a step of that size; crossfaded, each sample moves by little more than the ramp
        int32_t prev = 0, step = 0;
        for (int i = 0; i < 2000; i++) {
            if (i == 1000) {
                c.delay_ms = 0;
                x.set(c);
                x.prepare(48000);
            }
            int32_t l = i * 100, r = l, sub = 0;
            x.run(l, r, sub);
            if (i > 500) step = std::max(step, std::abs(sub - prev));
            prev = sub;
        }
        CHECK(step < 1000, "a delay change: no step on the sub (largest %d)", step);
        int32_t l = 0, r = 0, sub = 0;
        x.run(l, r, sub);
        l = r = 1000000;
        x.run(l, r, sub);
        CHECK(sub != 0, "no delay after the crossfade: at once");
    }

    {   // tone: flat is the samples as they are; a boost lowers the rest; balance and mono
        auto level = [](const ToneConfig& t, double hz, bool right) {
            Crossover x;
            BassConfig c;
            c.sub = BassConfig::OFF;
            x.set(c);
            x.set_tone(t);
            x.prepare(48000);
            double peak = 0;
            for (int i = 0; i < 48000; i++) {
                const double s = 1000000 * std::sin(2 * M_PI * hz * i / 48000);
                int32_t l = static_cast<int32_t>(s), r = right ? 0 : l, sub = 0;
                if (right) { r = static_cast<int32_t>(s); l = 0; }
                x.run(l, r, sub);
                if (i > 24000) peak = std::max(peak, std::fabs(static_cast<double>(right ? r : l)));
            }
            return 20 * std::log10(peak / 1000000);
        };
        Crossover x;
        BassConfig c;
        c.sub = BassConfig::OFF;
        x.set(c);
        x.prepare(48000);
        bool same = true;
        for (int i = 0; i < 1000; i++) {
            int32_t l = (i * 7919) % 8000000 - 4000000, r = -l, sub = 0, l0 = l, r0 = r;
            x.run(l, r, sub);
            same = same && l == l0 && r == r0;
        }
        CHECK(same, "flat tone: the samples exactly as they were");
        ToneConfig t;
        t.bass_db = 6;
        double lo = level(t, 30, false), mid = level(t, 1000, false);
        CHECK(std::fabs(lo - 0.0) < 0.5 && std::fabs(mid + 6.0) < 0.3, "bass +6: 30 Hz %.2f dB, 1 kHz %.2f dB (lowered 6 dB)", lo, mid);
        t = {};
        t.treble_db = -6;
        double hi = level(t, 16000, false), mid2 = level(t, 1000, false);
        CHECK(std::fabs(hi + 6.0) < 0.7 && std::fabs(mid2) < 0.3, "treble -6: 16 kHz %.2f dB, 1 kHz %.2f dB", hi, mid2);
        t = {};
        t.balance = -100;
        CHECK(level(t, 1000, true) < -100, "balance -100: the right silent");
        CHECK(std::fabs(level(t, 1000, false)) < 0.1, "balance -100: the left as it was");
        t = {};
        t.mono = true;
        CHECK(std::fabs(level(t, 1000, true) + 6.02) < 0.1, "mono: the right-only signal half on the right");
    }

    std::printf("%s (%d failed)\n", failed ? "FAILED" : "all passed", failed);
    return failed ? 1 : 0;
}
