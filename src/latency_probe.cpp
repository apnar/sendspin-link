// sendspin-link -L: the analog path's delay beyond what the output and capture code account for, measured with the
// Link's line out wired to its own line in (RCA to RCA).
//
// Bursts of white noise go out through AlsaOutput, whose played reports say when each frame leaves (the driver's
// delay, latency_us 0), and come back through AlsaCapture, which stamps every period with when its first sample was
// captured.  Each burst is found in the capture by cross-correlation; what is left between "leaves at" and
// "captured at" is the DAC's, the ADC's and the CS8422's own delay (its SRC included), together: one round trip,
// not split.  The daemon must not run (it holds both PCM devices): /run/sendspin-link.hold.
#include "alsa_capture.h"
#include "alsa_output.h"
#include "link_hw.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <random>
#include <thread>
#include <vector>

int latency_probe(int verbose) {
    constexpr uint32_t RATE = 48000;
    constexpr int BURSTS = 6, BURST = 4096, GAP = RATE;   // one 85 ms burst a second
    constexpr int LEAD = RATE;                            // a second of silence first: both streams settle

    LinkHw hw(verbose);
    hw.route_init();
    hw.set_input_mode(LinkHw::InputMode::RCA);
    hw.poll_input();
    hw.set_volume(60, false);                             // -9 dB: the line out into the line in, short of clipping

    // what was played: (frames played so far, when the last of them leaves)
    std::mutex mu;
    std::vector<std::pair<uint64_t, int64_t>> played;
    uint64_t played_frames = 0;
    AlsaOutput out(0, [&](uint32_t frames, int64_t finish_us) {
        std::lock_guard<std::mutex> l(mu);
        played_frames += frames;
        played.emplace_back(played_frames, finish_us);
    });

    // what was captured: the left channel, and every period's (first sample's index, its capture time)
    std::vector<int16_t> cap;
    std::vector<std::pair<size_t, int64_t>> marks;
    cap.reserve(static_cast<size_t>(RATE) * 10);
    AlsaCapture in(2, -60.0, [&](const uint8_t* pcm, size_t len, int64_t t) {
        std::lock_guard<std::mutex> l(mu);
        marks.emplace_back(cap.size(), t);
        auto* s = reinterpret_cast<const int16_t*>(pcm);
        for (size_t i = 0; i < len / 4; i++) cap.push_back(s[2 * i]);
    });

    // the signal: 16-bit stereo, a burst every second after the lead
    std::mt19937 rng(1234);
    std::uniform_int_distribution<int> noise(-16000, 16000);
    std::vector<int16_t> burst(BURST);
    for (auto& v : burst) v = static_cast<int16_t>(noise(rng));
    size_t total = LEAD + static_cast<size_t>(BURSTS) * GAP;
    std::vector<int16_t> sig(total * 2, 0);
    for (int b = 0; b < BURSTS; b++)
        for (int j = 0; j < BURST; j++) sig[(LEAD + b * GAP + j) * 2] = sig[(LEAD + b * GAP + j) * 2 + 1] = burst[j];

    if (!in.start()) { std::fprintf(stderr, "probe: no capture\n"); return 1; }
    in.set_streaming(true);
    if (!out.configure(RATE, 2, 16)) { std::fprintf(stderr, "probe: no output\n"); return 1; }
    std::fprintf(stderr, "probe: %d bursts, line out -> line in\n", BURSTS);
    const uint8_t* p = reinterpret_cast<const uint8_t*>(sig.data());
    size_t bytes = sig.size() * 2, done = 0;
    while (done < bytes) done += out.write(p + done, std::min<size_t>(bytes - done, RATE / 100 * 4), 200);
    std::this_thread::sleep_for(std::chrono::milliseconds(600));
    in.stop();
    out.close();

    std::lock_guard<std::mutex> l(mu);
    auto leaves = [&](uint64_t frame) -> int64_t {           // when output frame <frame> left
        for (auto& [n, t] : played)
            if (n > frame) return t - static_cast<int64_t>((n - 1 - frame) * 1000000 / RATE);
        return 0;
    };
    auto index_at = [&](int64_t us) -> long {                // the capture sample captured at <us>
        for (size_t m = 0; m + 1 < marks.size(); m++)
            if (marks[m + 1].second > us)
                return static_cast<long>(marks[m].first) + static_cast<long>((us - marks[m].second) * RATE / 1000000);
        return -1;
    };
    std::vector<double> res;
    for (int b = 0; b < BURSTS; b++) {
        int64_t t = leaves(static_cast<uint64_t>(LEAD) + static_cast<uint64_t>(b) * GAP);
        long i0 = t ? index_at(t) : -1;
        if (i0 < 0) { std::fprintf(stderr, "probe: burst %d: no timing\n", b); continue; }
        // lags -50 .. +200 ms around where the model says it is
        long best = 0; double bestc = 0, c_prev = 0, c_next = 0;
        std::vector<double> c(static_cast<size_t>(RATE / 4) + 1, 0);
        for (long d = -static_cast<long>(RATE) / 20; d <= static_cast<long>(RATE) / 5; d++) {
            long s0 = i0 + d;
            if (s0 < 0 || s0 + BURST > static_cast<long>(cap.size())) continue;
            double acc = 0;
            for (int j = 0; j < BURST; j++) acc += static_cast<double>(burst[j]) * cap[static_cast<size_t>(s0 + j)];
            c[static_cast<size_t>(d + RATE / 20)] = acc;
            if (std::fabs(acc) > std::fabs(bestc)) { bestc = acc; best = d; }
        }
        size_t bi = static_cast<size_t>(best + RATE / 20);
        if (bi > 0 && bi + 1 < c.size()) { c_prev = c[bi - 1]; c_next = c[bi + 1]; }
        double den = c_prev - 2 * bestc + c_next, frac = den != 0 ? 0.5 * (c_prev - c_next) / den : 0;
        double us = (best + frac) * 1e6 / RATE;
        int peak = 0;
        for (int j = 0; j < BURST; j++)
            peak = std::max(peak, std::abs(static_cast<int>(cap[static_cast<size_t>(std::max(0L, i0 + best + j))])));
        std::fprintf(stderr, "probe: burst %d: %+.0f us%s, peak %.1f dBFS\n", b, us, bestc < 0 ? " (inverted)" : "",
                     20 * std::log10(std::max(peak, 1) / 32768.0));
        res.push_back(us);
    }
    if (res.empty()) { std::fprintf(stderr, "probe: nothing found (is the line out wired to the line in?)\n"); return 1; }
    std::sort(res.begin(), res.end());
    std::fprintf(stderr, "probe: left beyond the model (the output's share, -l): median %.0f us (min %.0f, max %.0f, %zu bursts)\n",
                 res[res.size() / 2], res.front(), res.back(), res.size());
    return 0;
}
