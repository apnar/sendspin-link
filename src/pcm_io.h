// sendspin-link: one ALSA PCM, the few operations the output and the capture use, behind an interface so the
// tests can stand a fake device in for the kernel's (tests/alsa_io_test.cpp).
//
// The kernel's (pcm_kernel.cpp) is raw ioctls on /dev/snd/pcmC<card>D<device>{p,c} (no alsa-lib), opened
// non-blocking: transfer() moves what fits now and wait() polls with a timeout, so a stalled device can never hold
// a thread that is asked to stop.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

struct PcmConfig {
    bool capture = false;
    uint32_t rate = 48000;
    uint32_t channels = 2;
    uint32_t sample_bits = 16;      // 16: S16_LE; 32: S24_LE in a 32-bit word
    uint32_t period = 480;          // frames
    uint32_t periods = 4;
    uint32_t start_threshold = 1;   // frames written (playback) before the stream starts
};

class PcmIo {
public:
    virtual ~PcmIo() = default;
    // hw and sw params set, prepared (a capture also started); false with the reason logged
    virtual bool open(const PcmConfig& c) = 0;
    virtual void close() = 0;
    // Frames moved (> 0), or -errno: -EAGAIN nothing can move now, -EPIPE an xrun (prepare() again), -EINTR
    virtual long transfer(void* buf, uint32_t frames) = 0;
    // A transfer can make progress (or an error is waiting): > 0; the timeout passed: 0; poll failed: < 0
    virtual int wait(int timeout_ms) = 0;
    virtual bool prepare() = 0;
    virtual bool start() = 0;
    virtual void drop() = 0;
    // Frames between the application and the converter (SNDRV_PCM_IOCTL_DELAY); < 0 when it can't be read
    virtual long delay() = 0;
};

using PcmFactory = std::function<std::unique_ptr<PcmIo>()>;

// The kernel's PCM at path, e.g. /dev/snd/pcmC0D0p; tag names it in the log
std::unique_ptr<PcmIo> kernel_pcm(std::string path, std::string tag);
// The highest rate the PCM at path takes (its hw_params refined with nothing pinned), 0 when it cannot be opened:
// the kernel's codec drivers say whether 88.2/96 kHz playback is there
uint32_t pcm_max_rate(const std::string& path);

// Audio threads: SCHED_FIFO at prio (logged once per thread on failure, e.g. on a PC without the right), and their
// log lines deferred (written by the main loop, never waited on here)
void set_realtime(const char* tag, int prio);
