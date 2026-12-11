// sendspin-link: line-in capture straight from ALSA (alsa_capture.h says why)
#include "alsa_capture.h"

#include "sendspin/client.h"

#include <fcntl.h>
#include <sound/asound.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <vector>

namespace {

// hw_params as tinyalsa fills them: every mask and interval open, then the few we need pinned
snd_mask* mask(snd_pcm_hw_params& p, int n) { return &p.masks[n - SNDRV_PCM_HW_PARAM_FIRST_MASK]; }
snd_interval* ival(snd_pcm_hw_params& p, int n) { return &p.intervals[n - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL]; }

void set_mask(snd_pcm_hw_params& p, int n, unsigned bit) {
    snd_mask* m = mask(p, n);
    std::memset(m->bits, 0, sizeof m->bits);
    m->bits[bit >> 5] |= 1u << (bit & 31);
}

void set_int(snd_pcm_hw_params& p, int n, unsigned v) {
    snd_interval* i = ival(p, n);
    i->min = i->max = v;
    i->integer = 1;
}

void hw_init(snd_pcm_hw_params& p) {
    std::memset(&p, 0, sizeof p);
    for (int n = SNDRV_PCM_HW_PARAM_FIRST_MASK; n <= SNDRV_PCM_HW_PARAM_LAST_MASK; n++)
        std::memset(mask(p, n)->bits, 0xff, sizeof mask(p, n)->bits);
    for (int n = SNDRV_PCM_HW_PARAM_FIRST_INTERVAL; n <= SNDRV_PCM_HW_PARAM_LAST_INTERVAL; n++) {
        ival(p, n)->min = 0;
        ival(p, n)->max = ~0u;
    }
    p.rmask = ~0u;
    p.info = ~0u;
}

}  // namespace

bool AlsaCapture::open_pcm() {
    char path[64];
    std::snprintf(path, sizeof path, "/dev/snd/pcmC%dD%dc", CARD, device_);
    fd_ = ::open(path, O_RDWR | O_CLOEXEC);
    if (fd_ < 0) { std::fprintf(stderr, "capture: %s: %s\n", path, std::strerror(errno)); return false; }

    snd_pcm_hw_params hw;
    hw_init(hw);
    set_mask(hw, SNDRV_PCM_HW_PARAM_ACCESS, SNDRV_PCM_ACCESS_RW_INTERLEAVED);
    set_mask(hw, SNDRV_PCM_HW_PARAM_FORMAT, SNDRV_PCM_FORMAT_S16_LE);
    set_mask(hw, SNDRV_PCM_HW_PARAM_SUBFORMAT, SNDRV_PCM_SUBFORMAT_STD);
    set_int(hw, SNDRV_PCM_HW_PARAM_SAMPLE_BITS, 16);
    set_int(hw, SNDRV_PCM_HW_PARAM_FRAME_BITS, 16 * CHANNELS);
    set_int(hw, SNDRV_PCM_HW_PARAM_CHANNELS, CHANNELS);
    set_int(hw, SNDRV_PCM_HW_PARAM_RATE, RATE);
    set_int(hw, SNDRV_PCM_HW_PARAM_PERIOD_SIZE, PERIOD_FRAMES);
    set_int(hw, SNDRV_PCM_HW_PARAM_PERIODS, PERIODS);
    if (ioctl(fd_, SNDRV_PCM_IOCTL_HW_PARAMS, &hw)) {
        std::fprintf(stderr, "capture: device %d refuses 48 kHz stereo 16-bit, %u x %u frames: %s\n", device_, PERIODS,
                     PERIOD_FRAMES, std::strerror(errno));
        ::close(fd_); fd_ = -1;
        return false;
    }

    snd_pcm_sw_params sw;
    std::memset(&sw, 0, sizeof sw);
    sw.tstamp_mode = SNDRV_PCM_TSTAMP_ENABLE;
    sw.period_step = 1;
    sw.avail_min = PERIOD_FRAMES;
    sw.start_threshold = 1;
    sw.stop_threshold = PERIOD_FRAMES * PERIODS;      // a full buffer is an overrun: recover() starts again
    sw.boundary = PERIOD_FRAMES * PERIODS;
    while (sw.boundary * 2 <= 0x7fffffffu - PERIOD_FRAMES * PERIODS) sw.boundary *= 2;
    if (ioctl(fd_, SNDRV_PCM_IOCTL_SW_PARAMS, &sw)) {
        std::fprintf(stderr, "capture: sw params: %s\n", std::strerror(errno));
        ::close(fd_); fd_ = -1;
        return false;
    }
    return recover();
}

bool AlsaCapture::recover() {
    if (ioctl(fd_, SNDRV_PCM_IOCTL_PREPARE) || ioctl(fd_, SNDRV_PCM_IOCTL_START)) {
        std::fprintf(stderr, "capture: start: %s\n", std::strerror(errno));
        return false;
    }
    return true;
}

bool AlsaCapture::start() {
    if (!open_pcm()) return false;
    run_.store(true);
    thread_ = std::thread([this] { run(); });
    std::fprintf(stderr, "capture: card %d device %d, %u Hz %u ch, %u ms periods\n", CARD, device_, RATE, CHANNELS,
                 PERIOD_FRAMES * 1000 / RATE);
    return true;
}

void AlsaCapture::stop() {
    run_.store(false);
    if (thread_.joinable()) thread_.join();
    if (fd_ >= 0) { ::close(fd_); fd_ = -1; }
}

void AlsaCapture::run() {
    std::vector<int16_t> buf(PERIOD_FRAMES * CHANNELS);
    unsigned overruns = 0, reopens = 0;
    // An error other than an overrun (the device gone wrong under us): closed and opened again, 1 s, 2 s, ...
    // 30 s apart, rather than the line-in going dead until the daemon restarts
    auto reopen = [&] {
        if (fd_ >= 0) { ::close(fd_); fd_ = -1; }
        present_.store(false);
        above_ms_ = below_ms_ = 0;
        for (unsigned wait_s = 1; run_.load(); wait_s = wait_s < 30 ? wait_s * 2 : 30) {
            for (unsigned i = 0; i < wait_s * 10 && run_.load(); i++) std::this_thread::sleep_for(std::chrono::milliseconds(100));
            if (!run_.load()) return;
            if (open_pcm()) {
                std::fprintf(stderr, "capture: open again (%u)\n", ++reopens);
                return;
            }
        }
    };
    while (run_.load()) {
        if (fd_ < 0) { reopen(); continue; }
        snd_xferi x{};
        x.buf = buf.data();
        x.frames = PERIOD_FRAMES;
        if (ioctl(fd_, SNDRV_PCM_IOCTL_READI_FRAMES, &x)) {
            if (errno == EPIPE) {           // overrun: the reader fell 160 ms behind
                if (++overruns <= 5 || overruns % 100 == 0) std::fprintf(stderr, "capture: overrun %u\n", overruns);
                if (!recover()) reopen();
                continue;
            }
            if (errno == EINTR || errno == EAGAIN) continue;
            std::fprintf(stderr, "capture: read: %s\n", std::strerror(errno));
            reopen();
            continue;
        }
        int64_t now = sendspin::SendspinClient::now_us();
        // What the driver holds beyond this period is newer: the period's first sample is that much plus one
        // period older than now, and CAPTURE_LATENCY_US older again at the jack (the converters' own delay)
        snd_pcm_sframes_t delay = 0;
        if (ioctl(fd_, SNDRV_PCM_IOCTL_DELAY, &delay) || delay < 0) delay = 0;
        int64_t first_us = now - (static_cast<int64_t>(delay) + static_cast<int64_t>(x.result)) * 1000000 / RATE
                           - CAPTURE_LATENCY_US;
        if (x.result == static_cast<snd_pcm_sframes_t>(PERIOD_FRAMES)) on_period(buf.data(), first_us);
    }
    std::fprintf(stderr, "capture: stopped\n");
    present_.store(false);
}

void AlsaCapture::on_period(const int16_t* s, int64_t capture_us) {
    size_t n = PERIOD_FRAMES * CHANNELS;
    double sum = 0;
    for (size_t i = 0; i < n; i++) sum += static_cast<double>(s[i]) * s[i];
    double ms = sum / static_cast<double>(n);
    level_.store(ms > 0 ? static_cast<float>(10.0 * std::log10(ms / (32768.0 * 32768.0))) : -120.0f,
                 std::memory_order_relaxed);
    uint32_t period_ms = PERIOD_FRAMES * 1000 / RATE;
    if (ms >= threshold_ms_.load(std::memory_order_relaxed)) { above_ms_ += period_ms; below_ms_ = 0; }
    else { below_ms_ += period_ms; above_ms_ = 0; }
    if (!present_.load(std::memory_order_relaxed) && above_ms_ >= PRESENT_HOLD_MS) present_.store(true);
    if (present_.load(std::memory_order_relaxed) && below_ms_ >= absent_hold_ms_.load(std::memory_order_relaxed)) present_.store(false);

    if (streaming_.load(std::memory_order_relaxed) && sink_)
        sink_(reinterpret_cast<const uint8_t*>(s), n * sizeof(int16_t), capture_us);
}
