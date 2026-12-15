// sendspin-link: Bluetooth audio from a phone (A2DP sink), off by default (the bluetooth_audio setting).  On Linux's
// own Bluetooth stack, no BlueZ: the controller through BtRadio (bt_radio.h) as its AUDIO user, then L2CAP sockets:
//   - PSM 1: SDP (bt_sdp.h), what the Link offers;
//   - PSM 25: AVDTP (avdtp.h), the stream's setup, then its media channel (RTP carrying SBC, sbc_decoder.h);
//   - PSM 23: AVCTP for AVRCP (avrcp.h), the phone's volume and the action button's keys.
// One phone streams at a time.  Only phones paired with the Link get past its sockets: the kernel asks for an
// encrypted link (a link key), pairing ("just works", no code) is open only in a window the page or Home Assistant
// opens (2 minutes; the first phone to pair closes it), and a phone not on the Link's own list is turned away.  The
// list and its link keys: <state>/bluetooth-paired (0600; gone with a factory reset, never in a backup).
//
// The audio: decoded into a buffer (BUFFER_MS held back for the phone's uneven delivery), then fed to the output
// (App gives it the output: hooks) through DriftResampler, whose ratio keeps that buffer at its mark against the
// difference between the phone's clock and the DAC's.  The phone is told the whole delay (AVDTP delay reporting),
// so its video waits for the sound.
//
// Threads: one reads every socket (and decodes); one feeds the output (SCHED_FIFO); the radio's own for its events.
// The public functions may be called from any thread.
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "avdtp.h"
#include "avrcp.h"
#include "bt_radio.h"
#include "bt_sdp.h"
#include "drift_resampler.h"
#include "sbc_decoder.h"

class BtAudio {
public:
    static constexpr int BUFFER_MS = 120;          // held back from the phone, for its uneven delivery
    static constexpr int OUT_AHEAD_MS = 40;        // in the output's own buffer ahead of the DMA
    static constexpr int PAIR_SECONDS = 120;

    struct Hooks {
        std::function<uint32_t()> granted;         // the output given to Bluetooth: a count that grows with each
                                                   // grant (0: not ours)
        std::function<bool(uint32_t rate)> configure;                         // stereo, 16 bits
        std::function<size_t(const uint8_t*, size_t, uint32_t)> write;      // OutputFns::NOT_OURS when not ours
        std::function<long()> buffered;            // frames in the output not yet played (< 0: not ours)
        std::function<void(int pct)> volume;       // the phone set its volume (0..100); on the reading thread
        int64_t output_latency_ms = 0;             // the DMA and the DAC, for the delay the phone is told
    };

    struct Device {
        std::string addr, name;
    };
    struct Status {
        bool on = false;
        std::string state;                         // off, ready, pairing, connected, playing
        std::string device;                        // the phone connected
        std::string codec;
        int pairing_left = 0;                      // s
        std::vector<Device> paired;
        uint32_t underruns = 0;
    };

    BtAudio(BtRadio& radio, std::string paired_path, Hooks hooks);
    ~BtAudio();
    BtAudio(const BtAudio&) = delete;
    BtAudio& operator=(const BtAudio&) = delete;

    bool start(const std::string& name);           // the radio on for audio, the sockets listening
    void stop();                                    // the phone let go, the radio's audio off
    bool running() const { return run_.load(); }

    bool pair(int seconds);                         // a pairing window (0: closed); false when not running
    bool forget(const std::string& addr);           // a paired phone removed (and disconnected)

    bool streaming() const;                         // a phone sends audio (in the last 1.5 s)
    bool pairing() const;                           // the pairing window is open
    bool connected() const { return sig_fd_.load() >= 0; }
    int64_t last_audio_ms() const { return last_audio_ms_.load(); }
    void key(Avrcp::Key k);                         // to the connected phone (the action button)
    void set_volume(int pct);                       // the Link's volume, for the phone's slider
    Status status() const;

    // The main loop: the pairing window's end, the radio's health.  True when what status() says changed
    bool tick();

private:
    struct Conn {
        int fd = -1;
        int kind = 0;                               // PSM: 1 SDP, 25 AVDTP (signalling or media), 23 AVCTP
        uint8_t addr[6] = {};
        uint16_t omtu = 672;
        bool media = false;
    };
    void run();                                     // the sockets' thread
    void feed();                                    // the output's
    void accept_on(int lfd, int psm);
    void on_packet(Conn& c, const uint8_t* p, size_t n);
    void close_conn(size_t i);
    void media(const uint8_t* p, size_t n);
    void send_on(int fd, const std::string& msg);
    bool allowed(const uint8_t addr[6]);
    void load_paired();
    void save_paired();                             // mu_ held
    void send_delay_report();                       // mu_ held

    BtRadio& radio_;
    const std::string path_;
    Hooks hooks_;
    std::string name_;

    mutable std::mutex mu_;                         // everything below to the FIFO's
    std::vector<Conn> conns_;
    std::vector<BtRadio::LinkKey> keys_;
    std::map<std::string, std::string> names_;      // by address: the name each phone gave
    std::string peer_;                              // the phone streaming (its address), "" none
    std::string device_name_;
    int64_t pair_until_ms_ = 0;
    int pair_secs_shown_ = -1;
    std::string state_shown_;
    sdp::Server sdp_{sdp::audio_records()};
    AvdtpSink avdtp_;
    Avrcp avrcp_;
    std::atomic<int> sig_fd_{-1}, media_fd_{-1}, avctp_fd_{-1};
    int last_pct_ = -1;                             // the volume the phone last set (not echoed back to it)
    int link_pct_ = -1;                             // the Link's volume, as last told
    std::atomic<bool> started_{false};              // the stream started (AVDTP START), not suspended or closed
    int64_t next_health_ms_ = 0;

    // the decoded audio, for the feeder
    mutable std::mutex fifo_mu_;
    std::condition_variable fifo_cv_;
    std::vector<int16_t> fifo_;                     // stereo frames, a ring
    size_t fifo_head_ = 0, fifo_fill_ = 0;          // in frames
    uint32_t fifo_rate_ = 0;
    uint32_t fifo_gen_ = 0;                         // a new stream (flushed): the feeder starts again
    SbcDecoder sbc_;
    std::atomic<int64_t> last_audio_ms_{0};
    std::atomic<uint32_t> underruns_{0};
    uint16_t last_seq_ = 0;
    bool seq_valid_ = false;

    int listen_fd_[3] = {-1, -1, -1};
    int wake_fd_ = -1;
    std::thread io_thread_, feed_thread_;
    std::atomic<bool> run_{false};
};
