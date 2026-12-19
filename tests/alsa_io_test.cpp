// The output and the capture (alsa_output.h, alsa_capture.h) against a fake PCM device (pcm_io.h): every frame
// taken reported played exactly once (also through an underrun, a write error and a stall), the underrun retry, the
// played times, a stalled device dropped and prepared again, close() and stop() quick while the device takes
// nothing, and the capture's whole periods, timestamps, overruns and stalls.
#include "alsa_capture.h"
#include "alsa_output.h"

#include <atomic>
#include <cerrno>
#include <cmath>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

static int failed = 0;
#define CHECK(c, ...) do { if (!(c)) { std::printf("FAIL %s:%d: ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); failed++; } } while (0)

using namespace std::chrono_literals;

namespace {

// What the test sees of the fake device, shared with it (the output owns the device itself)
struct FakeState {
    std::mutex mu;
    std::deque<long> script;        // the next transfers' results (-errno), before any real transfer (playback:
                                    // the next transfers with audio in them)
    std::atomic<bool> stalled{false};   // nothing moves, wait() times out
    std::atomic<bool> always_epipe{false}, prepare_fails{false}, poll_fails{false};   // a device that does not recover
    std::atomic<uint64_t> transfers{0};
    std::atomic<int> opens{0}, prepares{0}, starts{0}, drops{0};
    std::atomic<long> delay{-1};
    uint32_t channels = 0, period = 0, sample_bits = 16;
    uint32_t rate = 0;
    uint32_t probe = 2;   // the channel looked at for audio: AOUT2 left on the Link's 6, the first of a woofer's 2
    // playback: frames written whose AOUT2 left sample is not zero (real audio, not the period's silence), and the
    // last such sample
    std::atomic<uint64_t> audio_frames{0};
    std::atomic<int32_t> last_aout2{0};
    std::atomic<bool> pair_differs{false};   // a woofer's two channels ever not the same
    std::atomic<bool> record{false};         // every frame's probe channel into samples (under mu)
    std::vector<int32_t> samples;
    // capture: frames given per transfer, and their sample value
    uint32_t chunk = 100;
    std::atomic<int16_t> value{1000};
};

class FakePcm final : public PcmIo {
public:
    explicit FakePcm(std::shared_ptr<FakeState> s) : s_(std::move(s)) {}
    bool open(const PcmConfig& c) override {
        capture_ = c.capture;
        s_->channels = c.channels;
        s_->period = c.period;
        s_->sample_bits = c.sample_bits;
        s_->rate = c.rate;
        ++s_->opens;
        ++s_->prepares;
        if (c.capture) ++s_->starts;
        return true;
    }
    void close() override {}
    long transfer(void* buf, uint32_t frames) override {
        ++s_->transfers;
        if (s_->always_epipe.load()) return -EPIPE;
        // playback: the script applies to periods with audio in them (the output writes silence between them)
        bool has_audio = capture_;
        if (!capture_) {
            const auto* p = static_cast<const int32_t*>(buf);
            for (uint32_t f = 0; f < frames && !has_audio; f++) has_audio = p[f * s_->channels + s_->probe] != 0;
        }
        if (has_audio) {
            std::lock_guard<std::mutex> l(s_->mu);
            if (!s_->script.empty()) {
                long r = s_->script.front();
                s_->script.pop_front();
                return r;
            }
        }
        if (s_->stalled.load()) return -EAGAIN;
        std::this_thread::sleep_for(1ms);
        if (capture_) {
            uint32_t n = std::min(frames, s_->chunk);
            if (s_->sample_bits == 32) {   // S24_LE in a 32-bit word: the same level, 8 more bits
                auto* p = static_cast<int32_t*>(buf);
                for (uint32_t i = 0; i < n * s_->channels; i++) p[i] = s_->value.load() * 256;
            } else {
                auto* p = static_cast<int16_t*>(buf);
                for (uint32_t i = 0; i < n * s_->channels; i++) p[i] = s_->value.load();
            }
            return static_cast<long>(n);
        }
        const auto* p = static_cast<const int32_t*>(buf);
        uint64_t audio = 0;
        for (uint32_t f = 0; f < frames; f++) {
            const int32_t v = p[f * s_->channels + s_->probe];
            if (s_->channels == 2 && p[f * 2] != p[f * 2 + 1]) s_->pair_differs = true;
            if (s_->record) {
                std::lock_guard<std::mutex> l(s_->mu);
                s_->samples.push_back(v);
            }
            audio += v != 0;
            if (v) s_->last_aout2 = v;
        }
        s_->audio_frames += audio;
        return static_cast<long>(frames);
    }
    int wait(int timeout_ms) override {
        if (s_->poll_fails.load()) return -1;
        if (s_->stalled.load()) { std::this_thread::sleep_for(std::chrono::milliseconds(timeout_ms)); return 0; }
        return 1;
    }
    bool prepare() override { ++s_->prepares; return !s_->prepare_fails.load(); }
    bool start() override { ++s_->starts; return true; }
    void drop() override { ++s_->drops; }
    long delay() override { return s_->delay.load(); }

private:
    std::shared_ptr<FakeState> s_;
    bool capture_ = false;
};

PcmFactory fake(const std::shared_ptr<FakeState>& s) {
    return [s] { return std::unique_ptr<PcmIo>(new FakePcm(s)); };
}

template <typename F>
bool eventually(F f, std::chrono::milliseconds limit = 3000ms) {
    auto end = std::chrono::steady_clock::now() + limit;
    while (std::chrono::steady_clock::now() < end) {
        if (f()) return true;
        std::this_thread::sleep_for(5ms);
    }
    return f();
}

struct Played {
    std::atomic<uint64_t> frames{0};
    std::atomic<int64_t> last_finish{0};
    AlsaOutput::PlayedFn fn() {
        return [this](uint32_t n, int64_t finish) { frames += n; last_finish = finish; };
    }
};

// 16-bit stereo, every sample 1000
std::vector<uint8_t> audio(uint32_t frames) {
    std::vector<uint8_t> v(frames * 4);
    for (uint32_t i = 0; i < frames * 2; i++) { v[i * 2] = 1000 & 0xff; v[i * 2 + 1] = 1000 >> 8; }
    return v;
}

void feed(AlsaOutput& o, uint32_t frames) {
    auto a = audio(frames);
    size_t at = 0;
    while (at < a.size()) at += o.write(a.data() + at, a.size() - at, 100);
}

void output_plain() {
    auto s = std::make_shared<FakeState>();
    Played p;
    AlsaOutput o(300, p.fn(), fake(s));
    CHECK(o.configure(48000, 2, 16), "configure");
    feed(o, 4800);
    CHECK(eventually([&] { return p.frames.load() == 4800; }), "played %llu of 4800", (unsigned long long)p.frames.load());
    CHECK(s->audio_frames.load() == 4800, "reached the device: %llu", (unsigned long long)s->audio_frames.load());
    CHECK(o.underruns() == 0 && o.stalls() == 0, "no glitches: %u %u", o.underruns(), o.stalls());
    o.close();
}

void output_underrun_retried() {
    auto s = std::make_shared<FakeState>();
    Played p;
    AlsaOutput o(300, p.fn(), fake(s));
    CHECK(o.configure(48000, 2, 16), "configure");
    feed(o, 4800);
    CHECK(eventually([&] { return p.frames.load() == 4800; }), "warm-up played");
    { std::lock_guard<std::mutex> l(s->mu); s->script.push_back(-EPIPE); }
    feed(o, 4800);
    CHECK(eventually([&] { return p.frames.load() == 9600; }), "played %llu of 9600", (unsigned long long)p.frames.load());
    CHECK(s->audio_frames.load() == 9600, "the underrun's period written again: %llu", (unsigned long long)s->audio_frames.load());
    CHECK(o.underruns() == 1, "underruns %u", o.underruns());
    o.close();
}

void output_lost_periods_reported() {
    auto s = std::make_shared<FakeState>();
    Played p;
    AlsaOutput o(300, p.fn(), fake(s));
    CHECK(o.configure(48000, 2, 16), "configure");
    feed(o, 4800);
    CHECK(eventually([&] { return p.frames.load() == 4800; }), "warm-up played");
    // two underruns on one period (lost), then a write error (lost): their frames still reported played
    { std::lock_guard<std::mutex> l(s->mu); s->script = {-EPIPE, -EPIPE, -EIO}; }
    feed(o, 4800);
    CHECK(eventually([&] { return p.frames.load() == 9600; }), "played %llu of 9600", (unsigned long long)p.frames.load());
    CHECK(o.underruns() == 2, "underruns %u", o.underruns());
    const uint64_t a = s->audio_frames.load();
    CHECK(a == 9600 - 2 * 480, "two periods lost: %llu", (unsigned long long)a);
    o.close();
    std::this_thread::sleep_for(50ms);
    CHECK(p.frames.load() == 9600, "still reported once each after close: %llu", (unsigned long long)p.frames.load());
}

// A device that never recovers (prepare fails after every underrun; poll fails at once): the real-time thread sleeps
// a period between tries instead of spinning
void output_no_spin() {
    for (int mode = 0; mode < 2; mode++) {
        auto s = std::make_shared<FakeState>();
        Played p;
        AlsaOutput o(300, p.fn(), fake(s));
        CHECK(o.configure(48000, 2, 16), "configure");
        feed(o, 960);
        CHECK(eventually([&] { return p.frames.load() == 960; }), "warm-up played");
        if (mode == 0) { s->prepare_fails = true; s->always_epipe = true; }
        else { s->poll_fails = true; s->stalled = true; }
        std::this_thread::sleep_for(50ms);
        const uint64_t t0 = s->transfers.load();
        std::this_thread::sleep_for(300ms);
        const uint64_t n = s->transfers.load() - t0;
        CHECK(n < 100, "%s: %llu tries in 300 ms", mode == 0 ? "prepare fails" : "poll fails", (unsigned long long)n);
        auto c0 = std::chrono::steady_clock::now();
        o.close();
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - c0).count();
        CHECK(ms < 400, "close took %lld ms", (long long)ms);
    }
}

void output_stall() {
    auto s = std::make_shared<FakeState>();
    Played p;
    AlsaOutput o(300, p.fn(), fake(s));
    CHECK(o.configure(48000, 2, 16), "configure");
    s->stalled = true;
    feed(o, 960);
    CHECK(eventually([&] { return o.stalls() >= 1; }, 3000ms), "stall counted");
    CHECK(eventually([&] { return s->drops.load() >= 1; }), "dropped");   // (counted just before the drop)
    s->stalled = false;
    feed(o, 960);
    CHECK(eventually([&] { return p.frames.load() == 1920; }), "played %llu of 1920", (unsigned long long)p.frames.load());
    // close() while the device takes nothing: heard within a wait step
    s->stalled = true;
    feed(o, 480);
    std::this_thread::sleep_for(50ms);
    auto t0 = std::chrono::steady_clock::now();
    o.close();
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    CHECK(ms < 400, "close took %lld ms", (long long)ms);
}

void output_played_time() {
    auto s = std::make_shared<FakeState>();
    s->delay = 960;   // 20 ms at 48 kHz still ahead of the period's last frame
    Played p;
    AlsaOutput o(300, p.fn(), fake(s), [] { return int64_t{5000000}; });
    CHECK(o.configure(48000, 2, 16), "configure");
    feed(o, 480);
    CHECK(eventually([&] { return p.frames.load() == 480; }), "played");
    CHECK(p.last_finish.load() == 5000000 + 20000 + 300, "finish %lld", (long long)p.last_finish.load());
    o.close();
}

// The digital pair's attenuation: unity bit-exact, -6 dB about half, -1 silent (and the RCA pair untouched)
void output_digital_att() {
    auto s = std::make_shared<FakeState>();
    Played p;
    AlsaOutput o(300, p.fn(), fake(s));
    CHECK(o.configure(48000, 2, 16), "configure");
    feed(o, 4800);
    CHECK(eventually([&] { return p.frames.load() == 4800; }), "played");
    CHECK(s->last_aout2.load() == 1000 * 256, "unity: bit-exact (%d)", s->last_aout2.load());
    o.set_digital_att(12);   // -6 dB
    feed(o, 9600);
    CHECK(eventually([&] { return p.frames.load() == 14400; }), "played");
    const double want = 1000 * 256 * std::pow(10.0, -6.0 / 20.0);
    CHECK(std::fabs(s->last_aout2.load() - want) <= 2, "-6 dB: %d, want %.0f", s->last_aout2.load(), want);
    o.set_digital_att(0);
    feed(o, 9600);
    CHECK(eventually([&] { return p.frames.load() == 24000; }), "played");
    CHECK(s->last_aout2.load() == 1000 * 256, "back to unity: bit-exact again (%d)", s->last_aout2.load());
    o.set_digital_att(-1);
    uint64_t before = s->audio_frames.load();
    feed(o, 9600);
    CHECK(eventually([&] { return p.frames.load() == 33600; }), "played");
    CHECK(s->audio_frames.load() - before < 2400, "silent: only the glide's first frames carry audio (%llu)",
          (unsigned long long)(s->audio_frames.load() - before));
    o.close();
}

void output_bad_format() {
    auto s = std::make_shared<FakeState>();
    Played p;
    AlsaOutput o(300, p.fn(), fake(s));
    CHECK(!o.configure(48000, 6, 16), "6 channels refused");
    CHECK(o.write(audio(10).data(), 40, 10) == 0, "nothing taken while not configured");
    CHECK(s->opens.load() == 0, "no device opened");
}

// A woofer (the Sub): 48 kHz only, 2 channels both the crossover's low-pass of the mix, silenced when muted
void output_woofer() {
    auto s = std::make_shared<FakeState>();
    s->probe = 0;
    Played p;
    AlsaOutput o(300, p.fn(), fake(s));
    o.set_layout(AlsaOutput::Layout::WOOFER);
    CHECK(o.device_rate(44100) == 48000, "a woofer plays at 48 kHz");
    CHECK(!o.configure(44100, 2, 16), "44.1 kHz refused");
    CHECK(s->opens.load() == 0, "no device opened for it");
    BassConfig bc;
    bc.crossover_hz = 80;
    o.set_bass(bc);
    CHECK(o.configure(48000, 2, 16), "configure");
    CHECK(s->channels == 2 && s->rate == 48000, "2 channels at 48 kHz (%u, %u)", s->channels, s->rate);
    s->record = true;
    feed(o, 9600);   // a constant: the low-pass passes it, 3 dB down (the pad), once settled
    CHECK(eventually([&] { return p.frames.load() == 9600; }), "played");
    const double want = 1000 * 256 * std::pow(10.0, -BassConfig::PAD_DB / 20.0);
    {
        std::lock_guard<std::mutex> l(s->mu);
        size_t i0 = 0;
        while (i0 < s->samples.size() && s->samples[i0] == 0) i0++;
        const double got = i0 + 4800 < s->samples.size() ? s->samples[i0 + 4800] : 0;
        CHECK(std::fabs(got - want) < 0.02 * want, "the low-pass, padded, settled: %.0f, want %.0f", got, want);
    }
    CHECK(!s->pair_differs.load(), "both channels the same");
    size_t n0;
    { std::lock_guard<std::mutex> l(s->mu); n0 = s->samples.size(); }
    o.set_digital_att(12);   // the woofer's volume: -6 dB, glided to
    feed(o, 9600);
    CHECK(eventually([&] { return p.frames.load() == 19200; }), "played");
    std::this_thread::sleep_for(50ms);
    {
        // the settled value is the one most of this block's samples have (the glide and the filter's edges are few)
        std::lock_guard<std::mutex> l(s->mu);
        std::map<int32_t, size_t> count;
        for (size_t i = n0; i < s->samples.size(); i++)
            if (s->samples[i]) count[s->samples[i]]++;
        int32_t mode = 0;
        size_t best = 0;
        for (const auto& [v, c] : count)
            if (c > best) { best = c; mode = v; }
        const double got = mode;
        const double w6 = want * std::pow(10.0, -6.0 / 20.0);
        CHECK(std::fabs(got - w6) < 0.02 * w6, "the volume: -6 dB in the samples: %.0f, want %.0f", got, w6);
    }
    o.set_muted(true);
    feed(o, 9600);
    CHECK(eventually([&] { return p.frames.load() == 28800; }), "played");
    std::this_thread::sleep_for(50ms);
    {
        std::lock_guard<std::mutex> l(s->mu);
        const size_t n = s->samples.size();
        size_t loud = 0;
        for (size_t i = n > 7000 ? n - 7000 : 0; i < n; i++) loud += s->samples[i] != 0;
        CHECK(n > 28800 && loud == 0, "muted: silent once the glide is over (%zu of the last 7000 not)", loud);
    }
    o.close();
}

void capture_periods() {
    auto s = std::make_shared<FakeState>();
    s->delay = 0;
    std::atomic<int> periods{0};
    std::atomic<int64_t> t{0};
    std::atomic<size_t> len{0};
    AlsaCapture c(3, -50.0, [&](const uint8_t*, size_t n, int64_t at) { ++periods; len = n; t = at; }, fake(s),
                  [] { return int64_t{9000000}; });
    CHECK(c.start(), "start");
    c.set_streaming(true);
    CHECK(eventually([&] { return periods.load() >= 3; }), "periods %d", periods.load());
    CHECK(len.load() == 960 * 2 * 2, "whole 20 ms periods: %zu bytes", len.load());
    CHECK(t.load() == 9000000 - 20000 - 1445, "first sample at %lld", (long long)t.load());
    CHECK(eventually([&] { return c.signal_present(); }), "signal present at -30 dBFS");
    { std::lock_guard<std::mutex> l(s->mu); s->script.push_back(-EPIPE); }
    CHECK(eventually([&] { return c.overruns() == 1; }), "overrun counted");
    int before = periods.load();
    CHECK(eventually([&] { return periods.load() > before + 2; }), "periods again after the overrun");
    c.stop();
}

// 24-bit: S24_LE words read, three bytes a sample to the source, the same level as 16-bit; the peak, and a clip
void capture_24bit_and_clip() {
    auto s = std::make_shared<FakeState>();
    s->delay = 0;
    std::atomic<size_t> len{0};
    std::atomic<int32_t> first{0};
    AlsaCapture c(3, -50.0, [&](const uint8_t* p, size_t n, int64_t) {
        len = n;
        first = static_cast<int32_t>(static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8 | static_cast<uint32_t>(p[2]) << 16);
    }, fake(s), [] { return int64_t{9000000}; });
    c.set_bits(24);
    CHECK(c.start(), "start");
    c.set_streaming(true);
    CHECK(s->sample_bits == 32, "opened as 32-bit words: %u", s->sample_bits);
    CHECK(eventually([&] { return len.load() == 960 * 2 * 3; }), "three bytes a sample: %zu", len.load());
    CHECK(first.load() == 1000 * 256, "the sample as it was: %d", first.load());
    CHECK(eventually([&] { return std::fabs(c.level_dbfs() - 20 * std::log10(1000 / 32768.0)) < 0.1; }), "level %.2f", c.level_dbfs());
    CHECK(std::fabs(c.peak_dbfs() - c.level_dbfs()) < 0.1 && !c.clipping(), "peak %.2f, no clipping", c.peak_dbfs());
    s->value = 32767;
    CHECK(eventually([&] { return c.clipping(); }), "full scale: clipping");
    CHECK(c.clips() >= 1 && c.peak_dbfs() > -0.01, "clips %u, peak %.3f", c.clips(), c.peak_dbfs());
    s->value = 1000;
    CHECK(eventually([&] { return !c.clipping(); }, 3500ms), "clipping over 2 s later");
    CHECK(eventually([&] { return c.peak_dbfs() < -20; }, 2500ms), "the peak falls back after a second: %.1f", c.peak_dbfs());
    c.stop();
}

void capture_stall() {
    auto s = std::make_shared<FakeState>();
    AlsaCapture c(3, -50.0, [](const uint8_t*, size_t, int64_t) {}, fake(s));
    CHECK(c.start(), "start");
    s->stalled = true;
    int starts = s->starts.load();
    CHECK(eventually([&] { return c.stalls() >= 1; }, 4000ms), "stall counted");
    CHECK(eventually([&] { return s->starts.load() > starts; }), "started again");   // (counted just before the restart)
    auto t0 = std::chrono::steady_clock::now();
    c.stop();
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    CHECK(ms < 400, "stop took %lld ms", (long long)ms);
}

}  // namespace

int main() {
    output_plain();
    output_underrun_retried();
    output_lost_periods_reported();
    output_no_spin();
    output_stall();
    output_played_time();
    output_digital_att();
    output_bad_format();
    output_woofer();
    capture_periods();
    capture_24bit_and_clip();
    capture_stall();
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("alsa_io_test: all passed\n");
    return failed ? 1 : 0;
}
