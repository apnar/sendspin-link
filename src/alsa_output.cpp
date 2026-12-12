// sendspin-link: the player role's output straight to ALSA (alsa_output.h says why and how)
#include "alsa_output.h"

#include "sendspin/client.h"

#include <fcntl.h>
#include <sound/asound.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>

namespace {

snd_mask* mask(snd_pcm_hw_params& p, int n) { return &p.masks[n - SNDRV_PCM_HW_PARAM_FIRST_MASK]; }
snd_interval* ival(snd_pcm_hw_params& p, int n) { return &p.intervals[n - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL]; }
void set_mask(snd_pcm_hw_params& p, int n, unsigned bit) {
    std::memset(mask(p, n)->bits, 0, sizeof mask(p, n)->bits);
    mask(p, n)->bits[bit >> 5] |= 1u << (bit & 31);
}
void set_int(snd_pcm_hw_params& p, int n, unsigned v) {
    ival(p, n)->min = ival(p, n)->max = v;
    ival(p, n)->integer = 1;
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

constexpr uint32_t PERIOD_MS = 10;
constexpr uint32_t PERIODS = 4;          // 40 ms in the DMA buffer

}  // namespace

AlsaOutput::~AlsaOutput() { close(); }

bool AlsaOutput::configure(uint32_t rate, uint8_t channels, uint8_t bits) {
    if ((bits != 16 && bits != 24 && bits != 32) || channels < 1 || channels > 2) {
        std::fprintf(stderr, "output: %u ch %u-bit audio not handled\n", channels, bits);
        return false;
    }
    if (fd_ >= 0 && rate == rate_ && channels == channels_ && bits == bits_) return true;
    if (fd_ >= 0) {
        // The old format's audio already taken plays out first (integration guide: it counts as queued until
        // reported played); what is still there after a second is reported as played and dropped
        std::unique_lock<std::mutex> l(mu_);
        room_.wait_for(l, std::chrono::seconds(1), [&] { return fill_ == 0; });
    }
    close();
    rate_ = rate;
    channels_ = channels;
    bits_ = bits;
    frame_bytes_ = static_cast<size_t>(channels) * (bits / 8);
    period_ = rate * PERIOD_MS / 1000;
    {
        std::lock_guard<std::mutex> l(mu_);
        ring_.assign(static_cast<size_t>(rate) / 2 * frame_bytes_, 0);   // 500 ms
        head_ = tail_ = fill_ = 0;
    }
    if (!open_pcm()) return false;
    run_.store(true);
    thread_ = std::thread([this] { run(); });
    std::fprintf(stderr, "output: ALSA card %d device %d, %u Hz %u-bit in, %u ch S24 out, %u ms x %u, latency %lld us\n",
                 CARD, DEVICE, rate, bits, OUT_CHANNELS, PERIOD_MS, PERIODS, static_cast<long long>(latency_us_));
    return true;
}

bool AlsaOutput::open_pcm() {
    char path[48];
    std::snprintf(path, sizeof path, "/dev/snd/pcmC%dD%dp", CARD, DEVICE);
    fd_ = ::open(path, O_RDWR | O_CLOEXEC);
    if (fd_ < 0) { std::fprintf(stderr, "output: %s: %s\n", path, std::strerror(errno)); return false; }

    snd_pcm_hw_params hw;
    hw_init(hw);
    set_mask(hw, SNDRV_PCM_HW_PARAM_ACCESS, SNDRV_PCM_ACCESS_RW_INTERLEAVED);
    set_mask(hw, SNDRV_PCM_HW_PARAM_FORMAT, SNDRV_PCM_FORMAT_S24_LE);
    set_mask(hw, SNDRV_PCM_HW_PARAM_SUBFORMAT, SNDRV_PCM_SUBFORMAT_STD);
    set_int(hw, SNDRV_PCM_HW_PARAM_SAMPLE_BITS, 32);
    set_int(hw, SNDRV_PCM_HW_PARAM_FRAME_BITS, 32 * OUT_CHANNELS);
    set_int(hw, SNDRV_PCM_HW_PARAM_CHANNELS, OUT_CHANNELS);
    set_int(hw, SNDRV_PCM_HW_PARAM_RATE, rate_);
    set_int(hw, SNDRV_PCM_HW_PARAM_PERIOD_SIZE, period_);
    set_int(hw, SNDRV_PCM_HW_PARAM_PERIODS, PERIODS);
    if (ioctl(fd_, SNDRV_PCM_IOCTL_HW_PARAMS, &hw)) {
        std::fprintf(stderr, "output: %u Hz, %u ch S24, %u x %u frames refused: %s\n", rate_, OUT_CHANNELS, PERIODS,
                     period_, std::strerror(errno));
        ::close(fd_); fd_ = -1;
        return false;
    }
    snd_pcm_sw_params sw;
    std::memset(&sw, 0, sizeof sw);
    sw.tstamp_mode = SNDRV_PCM_TSTAMP_ENABLE;
    sw.period_step = 1;
    sw.avail_min = period_;
    sw.start_threshold = period_ * 2;        // starts once two periods are in
    sw.stop_threshold = period_ * PERIODS;   // an empty buffer is an underrun: run() prepares it again
    sw.boundary = period_ * PERIODS;
    while (sw.boundary * 2 <= 0x7fffffffu - period_ * PERIODS) sw.boundary *= 2;
    if (ioctl(fd_, SNDRV_PCM_IOCTL_SW_PARAMS, &sw) || ioctl(fd_, SNDRV_PCM_IOCTL_PREPARE)) {
        std::fprintf(stderr, "output: sw params / prepare: %s\n", std::strerror(errno));
        ::close(fd_); fd_ = -1;
        return false;
    }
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

void AlsaOutput::run() {
    std::vector<uint8_t> in(period_ * frame_bytes_);
    std::vector<int32_t> out(static_cast<size_t>(period_) * OUT_CHANNELS);
    unsigned underruns = 0, write_errors = 0;
    while (run_.load()) {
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
            int32_t* o = &out[f * OUT_CHANNELS];
            o[0] = ml; o[1] = mr;       // AOUT1: RCA
            o[2] = s[0]; o[3] = s[1];   // AOUT2: headphones, S/PDIF
            o[4] = sub; o[5] = 0;       // AOUT3: the sub out, and a channel with no jack
        }
        snd_xferi x{};
        x.buf = out.data();
        x.frames = period_;
        if (ioctl(fd_, SNDRV_PCM_IOCTL_WRITEI_FRAMES, &x)) {
            if (errno == EPIPE) {
                if (++underruns <= 5 || underruns % 100 == 0) std::fprintf(stderr, "output: underrun %u\n", underruns);
                ioctl(fd_, SNDRV_PCM_IOCTL_PREPARE);
                continue;
            }
            if (errno == EINTR) continue;
            // a lasting error would otherwise log every period: the first few, then every 500th (~5 s)
            if (++write_errors <= 3 || write_errors % 500 == 0)
                std::fprintf(stderr, "output: write: %s (%u)\n", std::strerror(errno), write_errors);
            std::this_thread::sleep_for(std::chrono::milliseconds(PERIOD_MS));
            continue;
        }
        if (write_errors) { std::fprintf(stderr, "output: writing again after %u errors\n", write_errors); write_errors = 0; }
        if (frames && played_) {
            // The period's real frames come first, its silence after them: their last leaves when everything ALSA
            // holds now, less that silence, has gone out
            snd_pcm_sframes_t delay = 0;
            if (ioctl(fd_, SNDRV_PCM_IOCTL_DELAY, &delay) || delay < 0) delay = static_cast<snd_pcm_sframes_t>(period_) * 2;
            int64_t ahead = static_cast<int64_t>(delay) - static_cast<int64_t>(period_ - frames);
            if (ahead < 0) ahead = 0;
            played_(frames, sendspin::SendspinClient::now_us() + ahead * 1000000 / rate_ + latency_us_);
        }
    }
}

size_t AlsaOutput::write(const uint8_t* data, size_t len, uint32_t timeout_ms) {
    if (fd_ < 0 || !frame_bytes_) return 0;
    std::unique_lock<std::mutex> l(mu_);
    room_.wait_for(l, std::chrono::milliseconds(timeout_ms), [&] { return ring_.size() - fill_ >= frame_bytes_; });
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
    if (dropped && played_) played_(static_cast<uint32_t>(dropped), sendspin::SendspinClient::now_us());
}

void AlsaOutput::close() {
    clear();
    run_.store(false);
    room_.notify_all();
    if (thread_.joinable()) thread_.join();
    if (fd_ >= 0) {
        ioctl(fd_, SNDRV_PCM_IOCTL_DROP);
        ::close(fd_);
        fd_ = -1;
    }
}
