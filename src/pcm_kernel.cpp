// sendspin-link: the kernel's PCM (pcm_io.h): hw_params as tinyalsa fills them (every mask and interval open,
// then the few we need pinned), non-blocking transfers, poll() for the wait
#include "pcm_io.h"
#include "util/log.h"

#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <sound/asound.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>

namespace {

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

class KernelPcm final : public PcmIo {
public:
    KernelPcm(std::string path, std::string tag) : path_(std::move(path)), tag_(std::move(tag)) {}
    ~KernelPcm() override { close(); }

    bool open(const PcmConfig& c) override {
        close();
        capture_ = c.capture;
        fd_ = ::open(path_.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
        if (fd_ < 0) { LOGW(tag_.c_str(), "%s: %s", path_.c_str(), sl::log::err().c_str()); return false; }

        snd_pcm_hw_params hw;
        hw_init(hw);
        set_mask(hw, SNDRV_PCM_HW_PARAM_ACCESS, SNDRV_PCM_ACCESS_RW_INTERLEAVED);
        set_mask(hw, SNDRV_PCM_HW_PARAM_FORMAT, c.sample_bits == 16 ? SNDRV_PCM_FORMAT_S16_LE : SNDRV_PCM_FORMAT_S24_LE);
        set_mask(hw, SNDRV_PCM_HW_PARAM_SUBFORMAT, SNDRV_PCM_SUBFORMAT_STD);
        set_int(hw, SNDRV_PCM_HW_PARAM_SAMPLE_BITS, c.sample_bits);
        set_int(hw, SNDRV_PCM_HW_PARAM_FRAME_BITS, c.sample_bits * c.channels);
        set_int(hw, SNDRV_PCM_HW_PARAM_CHANNELS, c.channels);
        set_int(hw, SNDRV_PCM_HW_PARAM_RATE, c.rate);
        set_int(hw, SNDRV_PCM_HW_PARAM_PERIOD_SIZE, c.period);
        set_int(hw, SNDRV_PCM_HW_PARAM_PERIODS, c.periods);
        if (ioctl(fd_, SNDRV_PCM_IOCTL_HW_PARAMS, &hw)) {
            LOGW(tag_.c_str(), "%s: %u Hz, %u ch, %u-bit, %u x %u frames refused: %s", path_.c_str(), c.rate,
                 c.channels, c.sample_bits, c.periods, c.period, sl::log::err().c_str());
            close();
            return false;
        }
        snd_pcm_sw_params sw;
        std::memset(&sw, 0, sizeof sw);
        sw.tstamp_mode = SNDRV_PCM_TSTAMP_ENABLE;
        sw.period_step = 1;
        sw.avail_min = c.period;
        sw.start_threshold = c.capture ? 1 : c.start_threshold;
        sw.stop_threshold = c.period * c.periods;   // an empty (playback) or full (capture) buffer is an xrun
        sw.boundary = c.period * c.periods;
        while (sw.boundary * 2 <= 0x7fffffffu - c.period * c.periods) sw.boundary *= 2;
        if (ioctl(fd_, SNDRV_PCM_IOCTL_SW_PARAMS, &sw) || !prepare() || (c.capture && !start())) {
            LOGW(tag_.c_str(), "%s: sw params / prepare / start: %s", path_.c_str(), sl::log::err().c_str());
            close();
            return false;
        }
        return true;
    }

    void close() override {
        if (fd_ < 0) return;
        ioctl(fd_, SNDRV_PCM_IOCTL_DROP);
        ::close(fd_);
        fd_ = -1;
    }

    long transfer(void* buf, uint32_t frames) override {
        if (fd_ < 0) return -EBADF;
        snd_xferi x{};
        x.buf = buf;
        x.frames = frames;
        if (ioctl(fd_, capture_ ? SNDRV_PCM_IOCTL_READI_FRAMES : SNDRV_PCM_IOCTL_WRITEI_FRAMES, &x)) return -errno;
        return x.result > 0 ? static_cast<long>(x.result) : -EAGAIN;
    }

    int wait(int timeout_ms) override {
        if (fd_ < 0) return -1;
        pollfd p{fd_, static_cast<short>(capture_ ? POLLIN : POLLOUT), 0};
        int r = ::poll(&p, 1, timeout_ms);
        if (r < 0) return errno == EINTR ? 0 : -1;
        return r;
    }

    bool prepare() override { return fd_ >= 0 && ioctl(fd_, SNDRV_PCM_IOCTL_PREPARE) == 0; }
    bool start() override { return fd_ >= 0 && ioctl(fd_, SNDRV_PCM_IOCTL_START) == 0; }
    void drop() override { if (fd_ >= 0) ioctl(fd_, SNDRV_PCM_IOCTL_DROP); }

    long delay() override {
        snd_pcm_sframes_t d = 0;
        if (fd_ < 0 || ioctl(fd_, SNDRV_PCM_IOCTL_DELAY, &d)) return -1;
        return static_cast<long>(d);
    }

private:
    std::string path_, tag_;
    int fd_ = -1;
    bool capture_ = false;
};

}  // namespace

uint32_t pcm_max_rate(const std::string& path) {
    const int fd = ::open(path.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return 0;
    snd_pcm_hw_params hw;
    hw_init(hw);
    uint32_t r = ioctl(fd, SNDRV_PCM_IOCTL_HW_REFINE, &hw) == 0 ? ival(hw, SNDRV_PCM_HW_PARAM_RATE)->max : 0;
    ::close(fd);
    return r;
}

std::unique_ptr<PcmIo> kernel_pcm(std::string path, std::string tag) {
    return std::make_unique<KernelPcm>(std::move(path), std::move(tag));
}

void set_realtime(const char* tag, int prio) {
    sl::log::defer_this_thread();   // (its log lines written by another thread: util/log.h)
    sched_param p{};
    p.sched_priority = prio;
    int e = pthread_setschedparam(pthread_self(), SCHED_FIFO, &p);
    if (e) LOGW(tag, "real-time priority %d: %s", prio, sl::log::err(e).c_str());
}
