// sendspin-link: a Sendspin player and line-in source for the Amazon Echo Link (Android 7.1 / MT8516), on
// sendspin-cpp, with nothing of Amazon's framework running.
//
// Player role: decoded audio straight to ALSA at the stream's own rate (alsa_output), the CS42526's hardware
// volume (link_hw); -o opensl plays through AudioFlinger instead.  Source role: the selected input (RCA, optical,
// coax: link_hw) captured straight from ALSA (alsa_capture) and streamed to the server, Music Assistant's Sendspin
// Source plugin turning it into a Live Input; the input's level drives the signal-present report.  Controller
// role: the action button plays and pauses; the knob sets this player's volume, shown on the white LEDs.
// Discovery: _sendspin._tcp through Android's mdnsd (mdns_android), so the server dials our WebSocket; -s dials a
// known server as well.
#include "sendspin/client.h"
#include "sendspin/controller_role.h"
#include "sendspin/player_role.h"
#include "sendspin/source_role.h"

#include "file_persistence_provider.h"
// Targets (CMake SL_TARGET): android (the tethered Fire OS boot: SL_LINK_HW + __ANDROID__), link (Linux on the Link:
// SL_LINK_HW, a static musl build), host (a PC: stand-ins for protocol tests against a real server)
#ifdef SL_LINK_HW
#include "alsa_capture.h"
#include "alsa_output.h"
#include "link_hw.h"
#endif
#ifdef __ANDROID__
#include "mdns_android.h"
#include "opensl_output.h"
#elif defined(SL_LINK_HW)
#include "mdns_responder.h"
#else
#include "host_audio.h"
#endif

#include <getopt.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <thread>

using namespace sendspin;

#ifndef SENDSPIN_LINK_VERSION
#define SENDSPIN_LINK_VERSION "dev"
#endif

static std::atomic<bool> g_quit{false};
static void on_signal(int) { g_quit.store(true); }

static int64_t mono_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// The output as the player listener drives it, whichever backend it is
struct OutputFns {
    std::function<bool(uint32_t, uint8_t, uint8_t)> configure;
    std::function<size_t(const uint8_t*, size_t, uint32_t)> write;
    std::function<void()> clear;
};

struct Player : PlayerRoleListener {
    OutputFns out;
    std::function<void(uint8_t, bool)> volume;      // the volume and mute as they now are
    AudioFormat fmt{};
    bool open = false;
    std::atomic<int64_t> last_audio_ms{0};
    std::atomic<uint8_t> vol{100};
    std::atomic<bool> muted{false};

    size_t on_audio_output(std::span<const uint8_t> pcm, const AudioFormat& format, uint32_t timeout_ms) override {
        if (!open || format != fmt) {
            open = out.configure(format.sample_rate, format.channels, format.bits_per_sample);
            fmt = format;
            if (!open) return pcm.size();   // unplayable: drop rather than stall the sync task
        }
        if (!pcm.empty()) last_audio_ms.store(mono_ms());
        return out.write(pcm.data(), pcm.size(), timeout_ms);
    }
    void on_stream_end() override { out.clear(); }
    std::atomic<bool> shown{false};                 // a change to show on the LEDs (main loop)
    void on_volume_changed(uint8_t v) override { vol.store(v); volume(v, muted.load()); shown.store(true); }
    void on_mute_changed(bool m) override { muted.store(m); volume(vol.load(), m); }
    bool playing() const { return mono_ms() - last_audio_ms.load() < 1500; }
};

struct Source : SourceRoleListener {
    AlsaCapture* cap = nullptr;
    void on_streaming_started() override { fprintf(stderr, "source: streaming\n"); cap->set_streaming(true); }
    void on_streaming_stopped() override { fprintf(stderr, "source: stopped\n"); cap->set_streaming(false); }
};

struct Net : SendspinNetworkProvider {
    bool is_network_ready() override { return true; }
};

// The player's volume over restarts (the library starts every run at 0 and reports that to the server, which
// takes it): state/volume, written a moment after it last changed
static uint8_t volume_load(const std::string& path, uint8_t dflt) {
    FILE* f = fopen(path.c_str(), "r");
    if (!f) return dflt;
    int v = dflt;
    if (fscanf(f, "%d", &v) != 1 || v < 0 || v > 100) v = dflt;
    fclose(f);
    return static_cast<uint8_t>(v);
}

static void volume_save(const std::string& path, uint8_t v) {
    std::string tmp = path + ".tmp";
    FILE* f = fopen(tmp.c_str(), "w");
    if (!f) return;
    fprintf(f, "%u\n", v);
    fflush(f);
    fsync(fileno(f));
    fclose(f);
    rename(tmp.c_str(), path.c_str());
}

#ifdef SL_LINK_HW
int latency_probe(int verbose);   // latency_probe.cpp
#endif

static void usage(const char* p) {
    fprintf(stderr,
            "usage: %s [options]\n"
            "  -n NAME       name shown in Music Assistant (default \"Echo Link\")\n"
            "  -d DIR        state folder: identity and pairing (default /data/local/sendspin-link)\n"
            "  -s URL        also dial this server (ws://host:port/sendspin)\n"
            "  -p PORT       our WebSocket port (default %u)\n"
            "  -o OUTPUT     alsa (default: straight to the DACs, the stream's own rate) or opensl (AudioFlinger)\n"
            "  -l MS         output latency below the output, ms (default 0.3 for alsa: the DAC's share of the measured\n"
            "                round trip, -L; 80 for opensl)\n"
            "  -c DEVICE     line-in capture: ALSA PCM device on card 0 (default 2, the Link's MultiMedia1_Capture);\n"
            "                -1 = no source role\n"
            "  -i INPUT      auto (default: optical or coax when plugged, else RCA), rca, optical or coax\n"
            "  -t DBFS       signal-present threshold (default -50)\n"
            "  -k STEP       volume points per knob step (default 2)\n"
            "  -m            no mDNS announcement\n"
            "  -H HOST       mDNS host name, Linux build (default echo-link: echo-link.local)\n"
            "  -L            measure: the analog round trip with the line out wired to the line in, then exit\n"
            "  -v            info logging (-vv debug); note: info shows the Pairing PSK on first boot\n",
            p, SendspinClientConfig::DEFAULT_SERVER_PORT);
}

int main(int argc, char** argv) {
    std::string name = "Echo Link", state = "/data/local/sendspin-link", server, output = "alsa", input = "auto",
                mdns_host = "echo-link";
    unsigned port = SendspinClientConfig::DEFAULT_SERVER_PORT;
    double latency_ms = -1;
    int capdev = 2, knob_step = 2;
    double threshold = -50.0;
    int verbose = 0;
    bool mdns = true, probe = false;
    for (int c; (c = getopt(argc, argv, "n:d:s:p:o:l:c:i:t:k:H:mLvh")) != -1;) {
        switch (c) {
            case 'n': name = optarg; break;
            case 'd': state = optarg; break;
            case 's': server = optarg; break;
            case 'p': port = static_cast<unsigned>(atoi(optarg)); break;
            case 'o': output = optarg; break;
            case 'l': latency_ms = atof(optarg); break;
            case 'c': capdev = atoi(optarg); break;
            case 'i': input = optarg; break;
            case 't': threshold = atof(optarg); break;
            case 'k': knob_step = atoi(optarg); break;
            case 'm': mdns = false; break;
            case 'H': mdns_host = optarg; break;
            case 'L': probe = true; break;
            case 'v': verbose++; break;
            default: usage(argv[0]); return c == 'h' ? 0 : 2;
        }
    }
    if (output != "alsa" && output != "opensl") { usage(argv[0]); return 2; }
    (void)mdns_host;     // the Linux build's
    // alsa: the DAC's own delay below the DMA.  Measured on the Link (sendspin-link -L, line out wired to line in,
    // 2026-12-09): 1.745 ms round trip beyond the driver's figures, the DAC, the ADC and the CS8422's SRC together;
    // 0.3 ms of it taken as the DAC's (a delta-sigma DAC's filter: tenths of a millisecond), the rest the capture's
    // (alsa_capture.h CAPTURE_LATENCY_US).  An estimate of the split, not a measurement of it
    if (latency_ms < 0) latency_ms = output == "alsa" ? 0.3 : 80;
#ifdef SL_LINK_HW
    if (probe) return latency_probe(verbose);
#else
    (void)probe;
#endif
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    signal(SIGPIPE, SIG_IGN);
    mkdir(state.c_str(), 0700);
    // Warnings only by default: at INFO the library logs the Pairing PSK it provisions on first boot
    SendspinClient::set_log_level(verbose >= 2 ? LogLevel::DEBUG : verbose ? LogLevel::INFO : LogLevel::WARN);
    fprintf(stderr, "sendspin-link %s: \"%s\", state %s, port %u, output %s\n", SENDSPIN_LINK_VERSION, name.c_str(),
            state.c_str(), port, output.c_str());

    SendspinClientConfig config;
    config.name = name;
    config.product_name = "Echo Link (sendspin-link)";
    config.manufacturer = "Amazon";
    config.software_version = SENDSPIN_LINK_VERSION;
    config.server_port = static_cast<uint16_t>(port);
    SendspinClient client(std::move(config));

    PlayerRoleConfig pc;
#ifdef SL_LINK_HW
    if (output == "alsa") {
        // The DACs take the stream's own rate: no resampling of a CD's 44.1 kHz, hi-res up to 96 kHz, 24 bits
        for (uint32_t rate : {48000u, 44100u, 96000u, 88200u})
            for (uint8_t bits : {24, 16}) pc.audio_formats.push_back({SendspinCodecFormat::FLAC, 2, rate, bits});
        pc.audio_formats.push_back({SendspinCodecFormat::PCM, 2, 48000, 16});
    } else
#endif
    {
        pc.audio_formats = {
            {SendspinCodecFormat::FLAC, 2, 48000, 16},
#ifdef SENDSPIN_ENABLE_OPUS
            {SendspinCodecFormat::OPUS, 2, 48000, 16},
#endif
            {SendspinCodecFormat::PCM, 2, 48000, 16},
        };
    }
    auto& player = client.add_player(std::move(pc));
    auto played = [&player](uint32_t frames, int64_t finish_us) { player.notify_audio_played(frames, finish_us); };
    Player player_listener;

#ifdef SL_LINK_HW
    LinkHw hw(verbose);
    hw.route_init();
    hw.set_input_mode(input == "rca" ? LinkHw::InputMode::RCA : input == "optical" ? LinkHw::InputMode::OPTICAL
                      : input == "coax" ? LinkHw::InputMode::COAX : LinkHw::InputMode::AUTO);
    hw.poll_input();
    std::unique_ptr<AlsaOutput> alsa;
#ifdef __ANDROID__
    std::unique_ptr<OpenSLOutput> sl;
#endif
    if (output == "alsa") {
        alsa = std::make_unique<AlsaOutput>(static_cast<int64_t>(latency_ms * 1000), played);
        player_listener.out = {[&](uint32_t r, uint8_t c, uint8_t b) { return alsa->configure(r, c, b); },
                               [&](const uint8_t* d, size_t n, uint32_t t) { return alsa->write(d, n, t); },
                               [&] { alsa->clear(); }};
        player_listener.volume = [&hw](uint8_t v, bool m) { hw.set_volume(v, m); };
    } else {
#ifdef __ANDROID__
        sl = std::make_unique<OpenSLOutput>(static_cast<int64_t>(latency_ms * 1000), played);
        player_listener.out = {[&](uint32_t r, uint8_t c, uint8_t b) { return sl->configure(r, c, b); },
                               [&](const uint8_t* d, size_t n, uint32_t t) { return sl->write(d, n, t); },
                               [&] { sl->clear(); }};
        player_listener.volume = [&](uint8_t v, bool m) { sl->set_volume(v); sl->set_muted(m); hw.set_volume(100, false); };
#else
        fprintf(stderr, "output: opensl only on Android\n");
        return 2;
#endif
    }
#else
    OpenSLOutput host_out(static_cast<int64_t>(latency_ms * 1000), played);
    player_listener.out = {[&](uint32_t r, uint8_t c, uint8_t b) { return host_out.configure(r, c, b); },
                           [&](const uint8_t* d, size_t n, uint32_t t) { return host_out.write(d, n, t); },
                           [&] { host_out.clear(); }};
    player_listener.volume = [&](uint8_t v, bool m) { host_out.set_volume(v); host_out.set_muted(m); };
#endif
    player.set_listener(&player_listener);
    auto& controller = client.add_controller();

    SourceRole* source = nullptr;
    std::unique_ptr<AlsaCapture> cap;
    Source source_listener;
    if (capdev >= 0) {
        SourceRoleConfig sc;
        sc.sample_rate = AlsaCapture::RATE;
        sc.channels = AlsaCapture::CHANNELS;
        sc.bit_depth = 16;
        sc.codec = SendspinCodecFormat::FLAC;
        source = &client.add_source(sc);
        cap = std::make_unique<AlsaCapture>(capdev, threshold, [source](const uint8_t* pcm, size_t len, int64_t t) {
            source->write_audio(pcm, len, t);
        });
        source_listener.cap = cap.get();
        source->set_listener(&source_listener);
    }

    Net net;
    FilePersistenceProvider persist(state + "/sendspin.state");
    client.set_network_provider(&net);
    client.set_persistence_provider(&persist);

    if (!client.start()) { fprintf(stderr, "client start failed\n"); return 1; }
    fprintf(stderr, "client id %s\n", std::string(client.client_id()).c_str());
    // The pairing token (client id + Pairing PSK) is a secret: a 0600 file in the state folder, never the
    // log.  Music Assistant pairs with it (tools/ma-pair.py reads it on stdin)
    if (auto tok = client.client_pairing_token()) {
        std::string path = state + "/pairing-token";
        int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
        if (fd >= 0) { (void)!::write(fd, tok->data(), tok->size()); (void)!::write(fd, "\n", 1); ::close(fd); }
        fprintf(stderr, "pairing token in %s\n", path.c_str());
    }
#ifdef __ANDROID__
    std::unique_ptr<MdnsAndroid> announce;
    if (mdns) {
        announce = std::make_unique<MdnsAndroid>(name, static_cast<uint16_t>(port), "/sendspin");
        announce->start();
    }
#elif defined(SL_LINK_HW)
    std::unique_ptr<MdnsResponder> announce;
    if (mdns) {
        announce = std::make_unique<MdnsResponder>(name, mdns_host, static_cast<uint16_t>(port), "/sendspin");
        announce->start();
    }
#endif
#ifdef SL_LINK_HW
    if (!hw.start_controls()) fprintf(stderr, "controls: none found\n");
#else
    (void)mdns;
    (void)knob_step;
#endif
    const std::string vol_path = state + "/volume";
    uint8_t saved = volume_load(vol_path, 30);
    player_listener.vol.store(saved);
    player_listener.volume(saved, false);
    player.update_volume(saved);
#ifdef SL_LINK_HW
    hw.leds_ready(saved);
#endif
    auto vol_changed = std::chrono::steady_clock::time_point{};
    bool vol_dirty = false;
    if (!server.empty()) client.connect_to(server);
    if (cap && !cap->start()) fprintf(stderr, "capture: not available, the source role reports no signal\n");

    bool present = false, was_linked = false;
    auto last_log = std::chrono::steady_clock::now();
    while (!g_quit.load()) {
        client.loop();
#ifdef SL_LINK_HW
        if (hw.poll_input() && verbose) fprintf(stderr, "input: now %s\n", LinkHw::name(hw.input()));
        if (int d = hw.take_knob()) {
            int v = static_cast<int>(player_listener.vol.load()) + d * knob_step;
            v = v < 0 ? 0 : v > 100 ? 100 : v;
            player_listener.vol.store(static_cast<uint8_t>(v));
            player_listener.volume(static_cast<uint8_t>(v), player_listener.muted.load());
            player.update_volume(static_cast<uint8_t>(v));     // the server's view of this player follows
            hw.leds_volume(static_cast<uint8_t>(v));
        }
        if (player_listener.shown.exchange(false)) {
            hw.leds_volume(player_listener.vol.load(), false);   // the server's change: after a flourish
        }
        // "connected" once a server session is up and its clock synced (the rising edge: once a connection; a
        // first try keyed to the time bursts fired again with every burst a minute apart)
        if (bool linked = client.is_connected() && client.is_time_synced(); linked != was_linked) {
            was_linked = linked;
            if (linked) hw.leds_connected();
        }
        for (int n = hw.take_presses(); n > 0; n--) {
            bool pause = player_listener.playing();
            controller.send_command({.command = pause ? SendspinControllerCommand::PAUSE : SendspinControllerCommand::PLAY});
            fprintf(stderr, "button: %s\n", pause ? "pause" : "play");
        }
        hw.leds_tick();
#else
        (void)controller;
#endif
        if (uint8_t v = player_listener.vol.load(); v != saved || vol_dirty) {
            if (v != saved) { saved = v; vol_dirty = true; vol_changed = std::chrono::steady_clock::now(); }
            else if (std::chrono::steady_clock::now() - vol_changed > std::chrono::seconds(2)) {
                volume_save(vol_path, v);
                vol_dirty = false;
            }
        }
        if (cap && source) {
            bool p = cap->signal_present();
            if (p != present) {
                present = p;
                source->set_signal(p ? SourceSignal::PRESENT : SourceSignal::ABSENT);
                fprintf(stderr, "source: signal %s (%.1f dBFS)\n", p ? "present" : "absent", cap->level_dbfs());
            }
            auto now = std::chrono::steady_clock::now();
            if (verbose && now - last_log > std::chrono::seconds(10)) {
                fprintf(stderr, "source: level %.1f dBFS\n", cap->level_dbfs());
                last_log = now;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    fprintf(stderr, "stopping\n");
    if (cap) cap->stop();
    client.stop();
#ifdef SL_LINK_HW
    if (alsa) alsa->close();
#ifdef __ANDROID__
    if (sl) sl->close();
#endif
    hw.leds_off();
#else
    host_out.close();
#endif
    return 0;
}
