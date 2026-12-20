// sendspin-link: the daemon's start, main loop and stop (app.h)
#include "app.h"

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <csignal>
#include <string_view>
#include <thread>

#include "button_logic.h"
#ifdef SL_DEVICE
#include "link_hw.h"
#include "sub_hw.h"
#endif
#include "system_info.h"
#include "util/clock.h"
#include "util/fs.h"
#include "util/log.h"
#include "util/netinfo.h"
#include "util/proc.h"
#include "util/text.h"

#ifndef SENDSPIN_LINK_VERSION
#define SENDSPIN_LINK_VERSION "dev"
#endif

using namespace sendspin;
using sl::mono_ms;

#ifndef MCL_ONFAULT
#define MCL_ONFAULT 4
#endif

namespace {
std::atomic<bool> g_quit{false};
constexpr int64_t MULTI_PRESS_MS = 400;   // presses closer than this count together (two: next, three: previous)
constexpr int64_t PAUSE_CHECK_MS = 1500;  // a pause the server took has stopped the group by then

// The player's volume over restarts (the library starts every run at 0 and reports that to the server, which takes
// it): state/volume, written a moment after it last changed
uint8_t volume_load(const std::string& path, uint8_t dflt) {
    long v = sl::fs::read_long(path, dflt);
    return static_cast<uint8_t>(v < 0 || v > 100 ? dflt : v);
}
// The board for an id resolve_board gave.  On an Echo: its class (link: LinkHw, sub: SubHw), or for a board this build has no
// class for, Board itself (its caps, no hardware).  On a PC: host's stand-ins (host_audio.h) with the id's caps
std::unique_ptr<Board> make_board(const std::string& id, int verbose) {
    const BoardCaps* caps = board_caps(id);
    if (!caps) caps = board_caps("none");
#ifdef SL_DEVICE
    if (std::string_view(caps->id) == "link") return std::make_unique<LinkHw>(verbose);
    if (std::string_view(caps->id) == "sub") return std::make_unique<SubHw>(verbose);
    LOGW("board", "%s: no hardware support in this build: the network and the player only", caps->model);
    return std::make_unique<Board>(*caps);
#else
    (void)verbose;
    return std::make_unique<HostHw>(*caps);
#endif
}

// The board (board.h) settled before anything is made, and its name and host name where the command line gave none;
// no line-in on a board without inputs
Options with_board(Options o) {
    o.board = resolve_board(o.board);
    const BoardCaps& caps = *board_caps(o.board);
    if (o.name.empty()) o.name = caps.model;
    if (o.mdns_host.empty()) o.mdns_host = caps.host;
    if (!caps.inputs) o.capdev = -1;
    return o;
}
}  // namespace

void App::quit() { g_quit.store(true); }

App::App(Options o)
    : opt_(with_board(std::move(o))), settings_path_(opt_.state + "/config/settings.conf"),
      vol_path_(opt_.state + "/config/volume"), net_(ON_DEVICE, opt_.netconf, opt_.mdns_host, opt_.web_port),
      hw_(make_board(opt_.board, opt_.verbose)) {}

App::~App() {
    press_join();
    tone_join();
}

// Settings: the command line's as defaults, then settings.conf (the page's).  The mDNS host from network.conf
void App::load_settings() {
    std::map<std::string, std::string> d = {{"name", opt_.name}, {"input", opt_.input},
                                            {"signal_threshold", std::to_string(static_cast<int>(opt_.threshold))},
                                            {"knob_step", std::to_string(opt_.knob_step)}};
    std::string err;
    settings_apply(cfg_, d, &err);
    if (!err.empty()) LOGW("options", "%s", one_line(err).c_str());
    settings_load(cfg_, settings_path_);
    write_update_key();
    opt_.name = cfg_.name;
    if (!cfg_.line_in) opt_.capdev = -1;
    if (net_.enabled()) opt_.mdns_host = net_.load().hostname;
    net_.set_host(opt_.mdns_host);
}

// The player's formats and output, the controller, the source and its capture
void App::make_player() {
    PlayerRoleConfig pc;
    if (ON_DEVICE && hw_->caps().woofer) {
        // A woofer's output takes 48 kHz only (alsa_output.h Layout::WOOFER): Music Assistant resamples to it
        for (uint8_t bits : {24, 16}) pc.audio_formats.push_back({SendspinCodecFormat::FLAC, 2, 48000, bits});
        pc.audio_formats.push_back({SendspinCodecFormat::PCM, 2, 48000, 16});
    } else if (ON_DEVICE) {
        // The DACs take the stream's own rate (no resampling of a CD's 44.1 kHz), 24 bits.  88.2 and 96 kHz where the
        // kernel's codec drivers run the DACs in double-speed mode (kernel patch 2002; the device says so), listed
        // after 48 kHz: Music Assistant follows a track's own rate when the player lists it and otherwise takes the
        // first, so a hi-res track plays at its rate and anything else as before
        for (uint32_t rate : {48000u, 44100u})
            for (uint8_t bits : {24, 16}) pc.audio_formats.push_back({SendspinCodecFormat::FLAC, 2, rate, bits});
        pc.audio_formats.push_back({SendspinCodecFormat::PCM, 2, 48000, 16});
#ifdef SL_DEVICE
        // (the setting hires=48 keeps them off: an S/PDIF receiver that cannot take 96 kHz, say)
        if (cfg_.hires != "48") {
            if (const uint32_t top = pcm_max_rate("/dev/snd/pcmC0D0p"); top >= 96000) {
                pc.audio_formats.push_back({SendspinCodecFormat::FLAC, 2, 96000, 24});
                pc.audio_formats.push_back({SendspinCodecFormat::FLAC, 2, 88200, 24});
                LOGI("output", "88.2 and 96 kHz offered (the device takes up to %u Hz)", top);
            } else if (top == 0) {
                LOGW("output", "the output's rates could not be read (%s): up to 48 kHz offered", sl::log::err().c_str());
            }
        }
#endif
    } else {
        pc.audio_formats.push_back({SendspinCodecFormat::FLAC, 2, 48000, 16});
#ifdef SENDSPIN_ENABLE_OPUS
        pc.audio_formats.push_back({SendspinCodecFormat::OPUS, 2, 48000, 16});
#endif
        pc.audio_formats.push_back({SendspinCodecFormat::PCM, 2, 48000, 16});
    }
    player_ = &client_->add_player(std::move(pc));
    PlayerRole* player = player_;
    // (the monitor's and the test tone's frames are not the stream's: not reported)
    auto played = [this, player](uint32_t frames, int64_t finish_us) {
        if (owner_.load() == Owner::STREAM) player->notify_audio_played(frames, finish_us);
    };

    // The audio threads run SCHED_FIFO (pcm_kernel.cpp); with the daemon's pages locked as they are touched, a
    // period is never late for a page the kernel dropped under memory pressure (the daemon is a few MB)
    if (ON_DEVICE && mlockall(MCL_CURRENT | MCL_FUTURE | MCL_ONFAULT)) LOGW("main", "mlockall: %s", sl::log::err().c_str());
    hw_->route_init();
    apply_hw(cfg_);
    hw_->poll_input();
    out_ = std::make_unique<Output>(static_cast<int64_t>(opt_.latency_ms * 1000), played);
    Output* out = out_.get();
    // (a woofer's only volume is in the samples, and nothing has set it yet: silent until the saved volume is
    // restored after the client starts, not at full level for a stream that comes in first)
    if (hw_->caps().woofer) {
        out->set_layout(Output::Layout::WOOFER);
        out->set_muted(true);
    }
    // the stream takes the output from whoever has it (the monitor, the test tone: their buffered frames dropped)
    player_listener_.out = {[this, out](uint32_t r, uint8_t c, uint8_t b) {
                                if (out_yield_.load()) return false;   // (a phone is taking it: bt_tick)
                                std::lock_guard<std::mutex> l(out_mu_);
                                const Owner was = owner_.load();
                                // (a phone that started after this stream: the stream's chunks dropped until it
                                // stops, bt_tick)
                                if (was == Owner::BLUETOOTH && bt_block_stream_.load()) return false;
                                if (was == Owner::BLUETOOTH)
                                    LOGI("bt-audio", "a stream from Music Assistant takes the output from Bluetooth");
                                if (was == Owner::MONITOR)
                                    LOGI("monitor", "a stream from Music Assistant: the input off this Link's outputs");
                                if (was == Owner::TONE) LOGI("tone", "a stream started: the test tone stops");
                                if (was != Owner::STREAM && was != Owner::NONE) out->close();
                                owner_.store(Owner::STREAM);
                                return out->configure(r, c, b);
                            },
                            [this, out](const uint8_t* d, size_t n, uint32_t t) {
                                // (let go at once while a phone takes the output: the stream's writes hold the lock
                                // nearly all the time, so the main loop's try would otherwise wait on luck)
                                if (out_yield_.load()) return OutputFns::NOT_OURS;
                                std::lock_guard<std::mutex> l(out_mu_);
                                if (owner_.load() != Owner::STREAM) return OutputFns::NOT_OURS;
                                return out->write(d, n, t);
                            },
                            [this, out] {
                                std::lock_guard<std::mutex> l(out_mu_);
                                if (owner_.load() == Owner::STREAM) out->clear();
                            }};
    player_listener_.volume = [this](uint8_t v, bool m) { hw_->set_volume(v, m); };
    // a new stream from Music Assistant is newer than a phone that took the output from the old one (a live input
    // has no pause, so the old one may still be flowing: its chunks stay dropped, the new one plays)
    player_listener_.started = [this] { bt_block_stream_.store(false); };
    hw_->on_sub_trim = [out](int t) { out->set_sub_trim(t); };
    hw_->on_digital_att = [out](int a) { out->set_digital_att(a); };
    hw_->on_silence = [out](bool s) { out->set_muted(s); };
    player_->set_listener(&player_listener_);
    controller_ = &client_->add_controller();
    controller_->set_listener(&controller_listener_);
    // (the button's colour: shown on the ring when button_color is on)
    if (ON_DEVICE && hw_->caps().ring) client_->add_color().set_listener(&colour_);
    // the ring's visualizer: loudness and beats (else onsets) from the server, in time with the music (only when set:
    // a role)
    if (ON_DEVICE && hw_->caps().ring && cfg_.visualizer != "off") {
        VisualizerRoleConfig vc;
        vc.support.buffer_capacity = 4096;
        vc.stream.types = {VisualizerDataType::LOUDNESS, VisualizerDataType::BEAT, VisualizerDataType::PEAK};
        vc.stream.rate_max = 30;
        vc.display_offset_ms = 10;   // (the LED write's own few ms)
        client_->add_visualizer(vc).set_listener(&visual_);
        visual_on_ = true;
        visual_beat_ = cfg_.visualizer == "beat";
    }

    if (opt_.capdev >= 0) {
        SourceRoleConfig sc;
        sc.sample_rate = AlsaCapture::RATE;
        sc.channels = AlsaCapture::CHANNELS;
        sc.bit_depth = cfg_.line_in_bits == "16" ? 16 : 24;
        sc.codec = SendspinCodecFormat::FLAC;
        source_ = &client_->add_source(sc);
        SourceRole* source = source_;
        cap_ = std::make_unique<AlsaCapture>(opt_.capdev, cfg_.signal_threshold,
                                             [source](const uint8_t* pcm, size_t len, int64_t t) {
                                                 source->write_audio(pcm, len, t);
                                             });
        cap_->set_bits(sc.bit_depth);
        // the local monitor: each period to the output while it has it (never waiting, on the lock or for room: what
        // does not fit is dropped)
        cap_->set_monitor([this](const uint8_t* d, size_t n, int64_t) {
            if (owner_.load(std::memory_order_relaxed) != Owner::MONITOR) return;
            std::unique_lock<std::mutex> l(out_mu_, std::try_to_lock);
            if (l.owns_lock() && owner_.load() == Owner::MONITOR) out_->write(d, n, 0);
        });
        source_listener_.cap = cap_.get();
        source_->set_listener(&source_listener_);
    }
}

bool App::start_client() {
    client_->set_network_provider(&net_provider_);
    persist_ = std::make_unique<sendspin::FilePersistenceProvider>(opt_.state + "/config/sendspin.state");
    client_->set_persistence_provider(persist_.get());
    if (!client_->start()) {
        LOGW("main", "client start failed");
        return false;
    }
    client_id_ = std::string(client_->client_id());
    LOGI("main", "client id %s", client_id_.c_str());
    // The pairing token (client id + Pairing PSK) is a secret: a 0600 file in the configuration, never the log.  Music
    // Assistant pairs with it (tools/ma-pair.py reads it on stdin)
    if (auto tok = client_->client_pairing_token()) {
        pairing_token_.assign(tok->data(), tok->size());
        std::string path = opt_.state + "/config/pairing-token";
        int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
        if (fd >= 0) {
            (void)!::write(fd, tok->data(), tok->size());
            (void)!::write(fd, "\n", 1);
            ::close(fd);
        }
        LOGI("main", "pairing token in %s", path.c_str());
    }
    return true;
}

int App::run() {
    mkdir(opt_.state.c_str(), 0700);
    mkdir((opt_.state + "/config").c_str(), 0700);   // the unit's own configuration (settings, identity, pairing)
    load_settings();
    // Warnings only by default: at INFO the library logs the Pairing PSK it provisions on first boot
    SendspinClient::set_log_level(opt_.verbose >= 2 ? LogLevel::DEBUG : opt_.verbose ? LogLevel::INFO : LogLevel::WARN);
    sl::log::set_level(opt_.verbose ? sl::log::DEBUG : sl::log::INFO);
    LOGI("main", "sendspin-link %s: \"%s\", state %s, port %u", SENDSPIN_LINK_VERSION, opt_.name.c_str(),
         opt_.state.c_str(), opt_.port);

    SendspinClientConfig config;
    config.name = opt_.name;
    config.product_name = std::string(board_caps(opt_.board)->model) + " (sendspin-link)";
    config.manufacturer = "Amazon";
    config.software_version = SENDSPIN_LINK_VERSION;
    config.server_port = static_cast<uint16_t>(opt_.port);
    // pairing by a code: the settings page shows it (this device's display), the action button opens the window
    config.pairing_code_out_channels = {SendspinPairingCodeChannel::DISPLAY};
    config.pairing_code_formats = {SendspinPairingCodeFormat::DIGITS};
    client_ = std::make_unique<SendspinClient>(std::move(config));
    client_->set_listener(&client_events_);
    make_player();
    if (!start_client()) return 1;
    if (ON_DEVICE && opt_.mdns) {
        announce_ = std::make_unique<MdnsResponder>(opt_.name, opt_.mdns_host, static_cast<uint16_t>(opt_.port), "/sendspin");
        announce_->start();
    }
    if (!hw_->start_controls()) LOGI("controls", "none found");

    saved_volume_ = volume_load(vol_path_, 30);
    // the start-up volume at the first start since the Link booted; a restart (new settings, an update, a crash)
    // keeps the volume it had (/run is emptied at boot)
    const bool first_start = !ON_DEVICE || !sl::fs::exists("/run/sendspin-link.started");
    if (std::string why; ON_DEVICE && sl::fs::read_all("/run/sendspin-link.stop-reason", &why, 256)) {
        start_reason_ = sl::trim(why);
        unlink("/run/sendspin-link.stop-reason");
    } else {
        start_reason_ = first_start ? "the Link started" : "after a crash, or killed";
    }
    LOGI("main", "start: %s", start_reason_.c_str());
    if (ON_DEVICE) sl::fs::write_atomic("/run/sendspin-link.started", "", 0644);
    if (cfg_.startup_volume != "last" && first_start)
        saved_volume_ = static_cast<uint8_t>(sl::to_long(cfg_.startup_volume, saved_volume_));
    player_listener_.vol.store(saved_volume_);
    player_listener_.volume(saved_volume_, false);
    player_->update_volume(saved_volume_);
    hw_->leds_ready(saved_volume_);

    // Home Assistant (esphome_api.h): the node name is a host name that never changes (Home Assistant matches the
    // device by it and by the MAC): the board's host name ("echo-link", "echo-sub"), "-" and the MAC's last three
    // bytes, as ESPHome's name_add_mac_suffix
    mac_ = sl::net::device_mac();
    node_ = std::string(board_caps(opt_.board)->host) + "-";
    for (size_t i = mac_.size() >= 8 ? mac_.size() - 8 : 0; i < mac_.size(); i++)
        if (mac_[i] != ':') node_ += static_cast<char>(tolower(static_cast<unsigned char>(mac_[i])));
    clock_.start();
    start_bluetooth();   // (before the API and the page, which read it, and the setup, which shares its radio)
    start_api();
    start_web();
    start_setup();

    next_host_check_ms_ = mono_ms() + 5000;
    if (!opt_.server.empty()) client_->connect_to(opt_.server);
    playback_up_ = playback_present();
    capture_up_ = cap_ && cap_->start();
    if (cap_ && !capture_up_) LOGI("capture", "not available, the source role reports no signal");
    last_level_log_ms_ = mono_ms();
    while (!g_quit.load() && loop_once()) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    stop();
    sl::log::flush_deferred();
    if (ON_DEVICE) sl::fs::write_atomic("/run/sendspin-link.stop-reason", std::string(stop_reason_.load()) + "\n", 0644);
    // (an update on trial: this start ended in order, not in a crash; unless the trial itself failed)
    if (updater_ && !trial_failed_) updater_->stopped();
    return 0;
}

// The output's PCM device answers: it opens (closed again at once), or is busy (our own output has it)
bool App::playback_present() {
    const int fd = ::open("/dev/snd/pcmC0D0p", O_RDWR | O_NONBLOCK | O_CLOEXEC);
    if (fd >= 0) {
        ::close(fd);
        return true;
    }
    return errno == EBUSY;
}

bool App::loop_once() {
    sl::log::flush_deferred();   // (the audio threads' lines: util/log.h)
    client_->loop();
    group_playing_now_.store(group_playing());
    if (int64_t at = restart_at_.load(); at && mono_ms() >= at) {
        LOGI("main", "restarting for new settings");
        return false;
    }
    if (int64_t at = reboot_at_.load(); at && mono_ms() >= at) {
        reboot_at_.store(0);
        LOGI("main", "rebooting: %s", stop_reason_.load());
        sl::proc::run({"/sbin/reboot"}, false);   // (init's shutdown stops this player: link-down)
    }
    apply_settings();
    refresh_status();
    std::string time_source;
    {
        std::lock_guard<std::mutex> l(cfg_mu_);
        time_source = cfg_.time_source;
    }
    clock_.tick(time_source, api_ && api_->keyed_connected() > 0);
    publish_status();
    if (!host_name_same()) {
        stop_reason_.store("a new host name");
        return false;
    }
    controls();
    // the trial of an update: kept once its parts are up; one that never gets there ends, unreported as orderly, and
    // link-update has rebooted into the previous version's slot
    if (updater_ && updater_->confirm_if_due(mono_ms() - started_ms_, parts_up())) {
        trial_failed_ = true;
        stop_reason_.store("the update on trial did not work");
        return false;
    }
    rotate_log();
    announce_cycle();
    persist_volume();
    source_signal();
    return true;
}

// A changed cfg_ to the hardware, the crossover and the capture
void App::apply_settings() {
    if (!cfg_changed_.exchange(false)) return;
    std::lock_guard<std::mutex> l(cfg_mu_);
    const Settings& c = cfg_;
    apply_hw(c);
    BassConfig bc;
    bc.sub = c.sub_out == "off" ? BassConfig::OFF : c.sub_out == "full" ? BassConfig::FULL : BassConfig::LOWPASS;
    bc.crossover_hz = c.sub_crossover;
    bc.level_db = c.sub_level;
    bc.invert = c.sub_polarity == "inverted";
    bc.mains_highpass = c.mains_highpass;
    bc.delay_ms = c.sub_delay;
    if (hw_->caps().woofer) {   // (a woofer plays the low-pass alone: no sub out to choose, no mains)
        bc.sub = BassConfig::LOWPASS;
        bc.mains_highpass = false;
    }
    out_->set_bass(bc);
    ToneConfig tc;
    tc.bass_db = c.bass;
    tc.treble_db = c.treble;
    tc.balance = c.balance;
    tc.mono = c.rca_mono;
    out_->set_tone(tc);
    hw_->set_bass(bc);   // the sub's level and the filtered paths' pad on the DAC (crossover.h)
    if (cap_) {
        cap_->set_threshold(c.signal_threshold);
        cap_->set_absent_hold_ms(static_cast<uint32_t>(c.signal_hold) * 1000u);
    }
}

// The inputs, the outputs' options and the LEDs (also at start, before the first look at the inputs)
void App::apply_hw(const Settings& c) {
    hw_->set_input_mode(c.input == "rca" ? Board::InputMode::RCA : c.input == "optical" ? Board::InputMode::OPTICAL
                       : c.input == "coax" ? Board::InputMode::COAX : Board::InputMode::AUTO);
    hw_->set_coax_first(c.auto_priority == "coax");
    hw_->set_output_options(c.line_out == "fixed", c.line_out_level, c.max_volume);
    hw_->set_adc_gain(c.line_in_gain);
    hw_->set_digital_out(c.digital_out == "variable");
    hw_->set_hp_mutes_rca(c.hp_mutes_rca);
    if (c.syslog != syslog_applied_) {
        syslog_applied_ = c.syslog;
        sl::log::set_remote(c.syslog, opt_.mdns_host);
    }
    hw_->set_led_brightness(c.led_brightness);
    hw_->set_led_volume(c.led_volume);
    hw_->set_status_light(c.status_light);
    button_color_.store(c.button_color);
}

// The status for the page and Home Assistant, every 250 ms.  The network's state is read first, outside the settings
// lock (iw and wpa_cli: a slow one must not hold up the page)
void App::refresh_status() {
    const int64_t now = mono_ms();
    if (now < next_status_ms_) return;
    next_status_ms_ = now + 250;
    net_.poll();
    std::lock_guard<std::mutex> l(cfg_mu_);
    Status& s = status_;
    s.connected = client_->is_connected();
    s.synced = client_->is_time_synced();
    s.playing = player_listener_.playing();
    s.rate = s.playing ? player_listener_.rate.load() : 0;
    s.bits = player_listener_.bits.load();
    s.volume = player_listener_.vol.load();
    s.muted = player_listener_.muted.load();
    s.delay_ms = player_->get_output_delay_ms();
    if (cap_) {
        s.signal = cap_->signal_present();
        s.level = cap_->level_dbfs();
        s.peak = cap_->peak_dbfs();
        s.clipping = cap_->clipping();
        s.clips = cap_->clips();
        s.streaming = cap_->streaming();
        s.overruns = cap_->overruns();
        s.in_stalls = cap_->stalls();
    }
    if (out_) {
        s.underruns = out_->underruns();
        s.out_stalls = out_->stalls();
    }
    if (hw_->caps().inputs) s.input = cap_ ? board_input_name(hw_->input()) : "off";
    s.headphones = hw_->headphones();
    s.no_pcm = hw_->digital_no_pcm();
    s.iface = net_.iface();
    s.wifi_signal = net_.wifi_signal();
    s.wifi_security = net_.wifi_security();
    if (ON_DEVICE) s.soc_temp = soc_temp();
    if (bt_) {
        const BtAudio::Status b = bt_->status();
        const std::string who = b.device.empty() ? "" : ": " + b.device;
        s.bluetooth = b.state == "off" ? "Off" : b.state == "ready" ? "Ready" : b.state == "pairing" ? "Pairing"
                    : b.state == "playing" ? "Playing" + who : "Connected" + who;
    }
}

// A new host name (a network change confirmed, or reverted back): start again, for the mDNS name.  And the main
// loop's heartbeat for link-alive (the uptime second: the wall clock jumps when it is set)
bool App::host_name_same() {
    if (!ON_DEVICE) return true;
    const int64_t now = mono_ms();
    if (now < next_host_check_ms_) return true;
    next_host_check_ms_ = now + 5000;
    sl::fs::write_atomic("/run/sendspin-link.alive", std::to_string(sl::net::uptime_s()) + "\n", 0644);
    if (std::string h = net_.hostname_changed(); !h.empty()) {
        LOGI("network", "host name now %s, restarting", h.c_str());
        return false;
    }
    return true;
}

// The knob, the button, the input and the LEDs
void App::controls() {
    int knob_step;
    std::string button, knob_target;
    {
        std::lock_guard<std::mutex> l(cfg_mu_);
        knob_step = cfg_.knob_step;
        button = cfg_.button;
        knob_target = cfg_.knob_target;
    }
    if (hw_->poll_input()) LOGD("input", "now %s", board_input_name(hw_->input()));
    if (int d = hw_->take_knob()) {
        if (player_listener_.muted.load()) set_muted(false);   // turning the knob unmutes
        int gv = controller_listener_.group_volume.load();
        if (knob_target == "group" && gv >= 0 && controller_listener_.can(SendspinControllerCommand::VOLUME)) {
            // the group's volume: the server sets each member's (this one's through on_volume_changed); shown now
            int v = std::clamp(gv + d * knob_step, 0, 100);
            controller_listener_.group_volume.store(v);   // (turned again before the server's answer: from here)
            controller_->send_command({.command = SendspinControllerCommand::VOLUME, .volume = static_cast<uint8_t>(v)});
            hw_->leds_volume(static_cast<uint8_t>(v));
        } else {
            int v = std::clamp(static_cast<int>(player_listener_.vol.load()) + d * knob_step, 0, 100);
            player_listener_.vol.store(static_cast<uint8_t>(v));
            player_listener_.volume(static_cast<uint8_t>(v), player_listener_.muted.load());
            player_->update_volume(static_cast<uint8_t>(v));     // the server's view of this player follows
            hw_->leds_volume(static_cast<uint8_t>(v));
        }
    }
    if (player_listener_.shown.exchange(false)) hw_->leds_volume(player_listener_.vol.load(), false);   // after a flourish
    // the button in the music's colour while it plays (the setting), else the status light's green or dark
    hw_->leds_status_music(button_color_.load() && player_listener_.playing() ? colour_.rgb.load() : -1);
    // "connected" once a server session is up and its clock synced (the rising edge: once a connection; a first try
    // keyed to the time bursts fired again with every burst a minute apart)
    if (bool linked = client_->is_connected() && client_->is_time_synced(); linked != was_linked_) {
        was_linked_ = linked;
        hw_->leds_status_ok(linked);   // the status light (if on) follows it
        if (linked) hw_->leds_connected();
    }
    // The recovery: the action button held 10 s (the ring fills from 3 s) resets the network to DHCP and "automatic"
    // and clears the settings page's password, for a Link stranded by its settings
    if (int held = hw_->held_ms(); held >= 3000) hw_->leds_hold(held, 10000);
    if (hw_->take_long_hold(10000)) {
        LOGI("button", "held 10 s: network reset to DHCP and automatic, settings page password cleared");
        {
            std::lock_guard<std::mutex> l(cfg_mu_);
            change_settings({{"web_password", ""}}, nullptr);
        }
        net_.reset();
        hw_->leds_reset_done();
    }
    // (tests: /run/sendspin-link.improv-press stands for a press while a phone waits; only root can make it)
    if (improv_ && sl::fs::exists("/run/sendspin-link.improv-press")) {
        unlink("/run/sendspin-link.improv-press");
        LOGI("button", "a test press for the phone's setup: %s", improv_->authorize() ? "taken" : "no phone waits");
    }
    const int64_t now = mono_ms();
    int pressed = hw_->take_presses();
    // (tests: /run/sendspin-link.press, on a PC build under test <state>/test-press, holds a number of presses in a
    // row; only root can make the Link's)
    if (const std::string pf = press_file(); !pf.empty() && sl::fs::exists(pf)) {
        pressed += static_cast<int>(std::clamp(sl::fs::read_long(pf, 1), 1L, 5L));
        unlink(pf.c_str());
    }
    for (int n = pressed; n > 0; n--) {
        // a phone that waits for the button (setting up a Link that lost its network) takes the press
        if (improv_ && improv_->authorize()) {
            LOGI("button", "taken for the phone's setup");
            continue;
        }
        // an action asked for on the page, with no password to vouch for it: this press confirms it (not while music
        // plays here: then the press is the owner's play/pause, and a second one, with the music paused, confirms)
        if (!player_listener_.playing() && take_press()) continue;
        // a server asks to pair by a code: this press opens the pairing window that admits it (not while music
        // plays here: then the press is the owner's play/pause, not a yes to whoever asks)
        if (client_events_.window_wanted() && !player_listener_.playing()) {
            client_events_.window_since_ms.store(0);
            client_->confirm_pairing_window();
            LOGI("button", "pairing allowed");
            hw_->leds_authorized();
            continue;
        }
        presses_++;
        last_press_ms_ = now;
    }
    // presses in a row (each within MULTI_PRESS_MS of the last) count together once they stop: one plays/pauses
    // (or mutes), two skip to the next track, three go back
    if (presses_ && now - last_press_ms_ >= MULTI_PRESS_MS) {
        button_presses(presses_, button);
        presses_ = 0;
    }
    // the server took the pause but the group plays on (a live input it cannot pause): muted instead
    if (pause_check_ms_ && now >= pause_check_ms_) {
        pause_check_ms_ = 0;
        if (group_playing() && !player_listener_.muted.load()) {
            set_muted(true);
            LOGI("button", "the group still plays (a live source has no pause): muted instead; the next press unmutes");
        }
    }
    page_controls();
    bt_tick();
    monitor_tick();
    visual_tick();
    hw_->leds_muted(player_listener_.muted.load());
    network_light();
    press_tick();
    ap_tick();
    // the setup offered: Bluetooth's state, or the access point's (the slow blue breath)
    hw_->leds_setup(std::max(improv_ ? improv_->ring() : 0, ap_on_ ? 1 : 0));
    if (improv_) {
        if (improv_->take_identify()) hw_->leds_identify();
        if (improv_->take_authorized()) hw_->leds_authorized();
    }
    hw_->leds_tick();
}

void App::set_muted(bool m) {
    player_listener_.muted.store(m);
    player_listener_.volume(player_listener_.vol.load(), m);
    player_->update_muted(m);
}

bool App::group_playing() const {
    if (auto st = client_->group_state().playback_state) return *st == sendspin::SendspinPlaybackState::PLAYING;
    return player_listener_.playing();
}

void App::button_presses(int count, const std::string& button) {
    using C = SendspinControllerCommand;
    // the phone's while it has the output, or is connected and played last with nothing else playing here (its play
    // goes to it): play/pause, next, previous as AVRCP keys.  ("mute": the Link's own, as always)
    if (bt_ && bt_->connected() && button == "play_pause" &&
        (owner_.load() == Owner::BLUETOOTH ||
         (!player_listener_.playing() && bt_->last_audio_ms() && mono_ms() - bt_->last_audio_ms() < 30 * 60 * 1000))) {
        if (player_listener_.muted.load()) set_muted(false);
        const Avrcp::Key k = count >= 3 ? Avrcp::PREVIOUS : count == 2 ? Avrcp::NEXT
                           : bt_->streaming() ? Avrcp::PAUSE : Avrcp::PLAY;
        bt_->key(k);
        LOGI("button", "to the phone: %s", k == Avrcp::PREVIOUS ? "previous" : k == Avrcp::NEXT ? "next"
                                           : k == Avrcp::PAUSE ? "pause" : "play");
        return;
    }
    ButtonState st;
    st.muted = player_listener_.muted.load();
    st.playing = group_playing();
    st.state_known = controller_listener_.supported.load() != 0;
    st.can_pause = controller_listener_.can(C::PAUSE);
    st.can_next = controller_listener_.can(C::NEXT);
    st.can_previous = controller_listener_.can(C::PREVIOUS);
    switch (button_action(count, button, st)) {
        case ButtonAction::NONE: return;
        case ButtonAction::PLAY: controller_->send_command({.command = C::PLAY}); LOGI("button", "play"); return;
        case ButtonAction::PAUSE:
            controller_->send_command({.command = C::PAUSE});
            pause_check_ms_ = mono_ms() + PAUSE_CHECK_MS;
            LOGI("button", "pause");
            return;
        case ButtonAction::NEXT: controller_->send_command({.command = C::NEXT}); LOGI("button", "two presses: next"); return;
        case ButtonAction::PREVIOUS:
            controller_->send_command({.command = C::PREVIOUS});
            LOGI("button", "three presses: previous");
            return;
        case ButtonAction::MUTE:
            set_muted(true);
            LOGI("button", st.playing && button != "mute" ? "the source has no pause (a live input): muted instead" : "mute");
            return;
        case ButtonAction::UNMUTE: set_muted(false); LOGI("button", "unmute"); return;
        case ButtonAction::UNMUTE_AND_PLAY:
            set_muted(false);
            controller_->send_command({.command = C::PLAY});
            LOGI("button", "unmute and play");
            return;
        case ButtonAction::NOT_OFFERED: LOGI("button", "%d presses: the server offers no %s now", count, count == 2 ? "next" : "previous"); return;
    }
}

void App::page_controls() {
    std::vector<std::pair<std::string, int>> asked;
    {
        std::lock_guard<std::mutex> l(control_mu_);
        asked.swap(control_asked_);
    }
    using C = SendspinControllerCommand;
    for (const auto& [a, v] : asked) {
        if (a == "volume") {
            if (player_listener_.muted.load()) set_muted(false);
            player_listener_.vol.store(static_cast<uint8_t>(v));
            player_listener_.volume(static_cast<uint8_t>(v), false);
            player_->update_volume(static_cast<uint8_t>(v));
            hw_->leds_volume(static_cast<uint8_t>(v));
        } else if (a == "mute" || a == "unmute") {
            set_muted(a == "mute");
        } else {
            C c = a == "play" ? C::PLAY : a == "pause" ? C::PAUSE : a == "next" ? C::NEXT : C::PREVIOUS;
            controller_->send_command({.command = c});
            if (c == C::PAUSE) pause_check_ms_ = mono_ms() + PAUSE_CHECK_MS;   // (a live input: muted instead)
        }
        LOGI("page", "%s%s", a.c_str(), a == "volume" ? (" " + std::to_string(v)).c_str() : "");
    }
}

// The test tone: 1.5 s of 440 Hz on the left, then the right, then 2 s of 50 Hz on both (the sub plays that through
// its low-pass), at -12 dBFS with 20 ms fades, through the normal output path at the player's volume.  Refused while
// anything plays; a stream that starts meanwhile takes the output (owner_) and ends it at once.  Called from the
// web server's thread and from Home Assistant's connections: one at a time (tone_mu_)
std::string App::test_tone() {
    if (!ON_DEVICE) return sl::json_fail("no outputs on this build");
    std::lock_guard<std::mutex> l(tone_mu_);
    if (stopping_.load()) return sl::json_fail("the player is stopping");
    if (tone_on_.load()) return sl::json_fail("a test tone is playing");
    if (owner_.load() == Owner::MONITOR) return sl::json_fail("the input plays here (Play the input here): stop it first");
    if (owner_.load() == Owner::BLUETOOTH || (bt_ && bt_->streaming()))
        return sl::json_fail("a phone plays over Bluetooth: stop it first");
    if (player_listener_.playing() || group_playing_now_.load()) return sl::json_fail("something is playing: stop it first");
    if (player_listener_.muted.load()) return sl::json_fail("the player is muted: unmute it first");
    if (player_listener_.vol.load() == 0) return sl::json_fail("the volume is 0: turn it up first");
    tone_join();
    tone_on_.store(true);
    tone_abort_.store(false);
    tone_thread_ = std::thread([this] { tone_run(); });
    return sl::Json().add("ok", true).add("seconds", hw_->caps().woofer ? 2 : 6).str();
}

void App::tone_run() {
    constexpr uint32_t RATE = 48000, CHUNK = RATE / 50;   // 20 ms
    struct Part { int ch; double hz, s; };                // ch: 1 left, 2 right, 3 both, 0 silence
    const Part parts[] = {{1, 440, 1.5}, {0, 0, 0.4}, {2, 440, 1.5}, {0, 0, 0.4}, {3, 50, 2.0}};
    bool ours = false;
    {
        std::lock_guard<std::mutex> l(out_mu_);
        // (checked again under the lock: a stream may have started since test_tone())
        if (!player_listener_.playing() && owner_.load() != Owner::MONITOR && owner_.load() != Owner::BLUETOOTH) {
            if (owner_.load() != Owner::NONE) out_->close();
            owner_.store(Owner::TONE);
            ours = out_->configure(RATE, 2, 16);
            if (!ours) owner_.store(Owner::NONE);
        }
    }
    // A chunk to the output while it is the tone's (false: taken, aborted, or nothing taken for a second)
    auto put = [this](const uint8_t* b, size_t len) {
        int idle = 0;
        for (size_t at = 0; at < len;) {
            if (tone_abort_.load()) return false;
            std::unique_lock<std::mutex> l(out_mu_);
            if (owner_.load() != Owner::TONE) return false;
            const size_t n = out_->write(b + at, len - at, 20);
            l.unlock();
            if (n) idle = 0;
            else if (++idle >= 50) return false;   // (a device that takes nothing: no spinning on it)
            at += n;
        }
        return true;
    };
    bool whole = ours;
    if (ours) {
        LOGI("tone", "%s", hw_->caps().woofer ? "test tone: 50 Hz" : "test tone: left, right, then 50 Hz for the sub");
        std::vector<int16_t> buf(CHUNK * 2);
        const double amp = 0.25 * 32767;
        for (const Part& p : parts) {
            if (hw_->caps().woofer && p.ch != 3) continue;   // (a woofer plays the low-pass alone: the 50 Hz)
            const auto n = static_cast<uint32_t>(p.s * RATE);
            double ph = 0;
            for (uint32_t done = 0; done < n && whole;) {
                const uint32_t k = std::min(CHUNK, n - done);
                for (uint32_t i = 0; i < k; i++, done++) {
                    const double fade = std::min({1.0, done / (0.02 * RATE), (n - done) / (0.02 * RATE)});
                    const auto v = static_cast<int16_t>(p.ch ? amp * fade * std::sin(ph) : 0);
                    ph += 2 * M_PI * p.hz / RATE;
                    buf[i * 2] = p.ch & 1 ? v : 0;
                    buf[i * 2 + 1] = p.ch & 2 ? v : 0;
                }
                whole = put(reinterpret_cast<const uint8_t*>(buf.data()), k * 4);
            }
            if (!whole) break;
        }
        // the buffered half second plays out, then the output is closed and whoever comes next configures it
        for (int i = 0; i < 7 && whole && !tone_abort_.load(); i++) std::this_thread::sleep_for(std::chrono::milliseconds(100));
        std::lock_guard<std::mutex> l(out_mu_);
        if (owner_.load() == Owner::TONE) {
            out_->close();
            owner_.store(Owner::NONE);
        }
    }
    LOGI("tone", "%s", !ours ? "not played: the output is in use" : whole ? "done" : "stopped");
    tone_on_.store(false);
}

void App::tone_join() {
    tone_abort_.store(true);
    if (tone_thread_.joinable()) tone_thread_.join();
}

// The visualizer on the ring while data comes (the last loudness under 300 ms old, or a beat in the last 2 s)
void App::visual_tick() {
    if (!visual_on_) return;
    const int64_t now = mono_ms();
    const bool beat = visual_beat_;
    const bool live = visual_.streaming.load() && !player_listener_.muted.load() &&
                      (beat ? now - visual_.beat_ms.load() < 2000 : now - visual_.loudness_ms.load() < 300);
    if (!live) {
        hw_->leds_visual_off();
        return;
    }
    hw_->leds_visual(beat, visual_.loudness.load(), static_cast<long>(now - visual_.beat_ms.load()), visual_.downbeat.load());
}

// The local monitor: on when the setting allows (no_server: while no Music Assistant is connected; idle: whenever
// nothing plays here, after 5 s of signal so Music Assistant's own autostart comes first) and the input has signal;
// off when that ends (the output closed, the player configures it again) or a stream takes the output
void App::monitor_tick() {
    if (!cap_) return;
    std::string mode;
    {
        std::lock_guard<std::mutex> l(cfg_mu_);
        mode = cfg_.monitor;
    }
    const int64_t now = mono_ms();
    const bool quiet = cap_->signal_present() && !tone_on_.load() && !player_listener_.playing() &&
                       !(bt_ && bt_->streaming()) && owner_.load() != Owner::BLUETOOTH;
    if (!quiet) mon_idle_since_ms_ = -1;
    else if (mon_idle_since_ms_ < 0) mon_idle_since_ms_ = now;
    bool want = quiet && mode != "off" && now >= mon_retry_ms_;
    if (mode == "no_server") want = want && !client_->is_connected();
    if (mode == "idle") want = want && now - mon_idle_since_ms_ >= 5000;
    if (want == (owner_.load() == Owner::MONITOR)) return;
    // (try_lock: a stream's write holds the lock for up to its timeout; the next tick tries again)
    std::unique_lock<std::mutex> l(out_mu_, std::try_to_lock);
    if (!l.owns_lock()) return;
    if (want) {
        // checked again under the lock: a stream or the tone may have taken the output since
        if (player_listener_.playing() || tone_on_.load() || owner_.load() == Owner::TONE ||
            owner_.load() == Owner::BLUETOOTH)
            return;
        if (owner_.load() != Owner::NONE) out_->close();
        owner_.store(Owner::MONITOR);
        if (out_->configure(AlsaCapture::RATE, AlsaCapture::CHANNELS, static_cast<uint8_t>(cap_->bits()))) {
            LOGI("monitor", "the input plays here (%s)", mode == "no_server" ? "no Music Assistant" : "nothing else plays");
        } else {
            owner_.store(Owner::NONE);
            mon_retry_ms_ = now + 5000;
            LOGW("monitor", "the output did not open: tried again in 5 s");
        }
    } else if (owner_.load() == Owner::MONITOR) {
        out_->close();
        owner_.store(Owner::NONE);
        LOGI("monitor", "the input no longer plays here");
    }
}

// No network for 5 s: the ring's tick-tock (led_frames.h), once a second looked at.  "No network" is no address on
// Ethernet or Wi-Fi whose link has a carrier: an unplugged cable keeps its address (the kernel leaves it in place), so
// the address alone never showed a pulled cable (seen on the Link, 2026-12-14)
void App::network_light() {
    const int64_t now = mono_ms();
    if (now < next_net_look_ms_) return;
    next_net_look_ms_ = now + 1000;
    if (sl::net::lan_online()) {
        net_down_since_ms_ = -1;
        hw_->leds_net_down(false);
        return;
    }
    if (net_down_since_ms_ < 0) net_down_since_ms_ = now;
    hw_->leds_net_down(now - net_down_since_ms_ >= 5000);
}

// Music Assistant dials the Link.  A connection that dropped without a goodbye (the network, not either end) and
// carried no playback is a finished session to aiosendspin: it does not redial, and mDNS updates for the same service
// stay blocked until the service is removed and added again.  So while no server is connected the Sendspin service is
// withdrawn and announced again, 5 s after the drop, then 1, 2 and 5 min apart and every 5 min after that.  An unpair
// in Music Assistant stays: its block outlives a removal.  (Cut off from MA for 15 min, the Link was never dialled
// again until this: docs/findings.md.)  The same holds across a crash or a power cut while idle, so a start with no
// server after 20 s runs the same cycle.  A clean stop (a restart, a reboot: link-down waits for it) says goodbye
// and MA dials within seconds, so the cycle is a fallback; each use is logged.  (A workaround for aiosendspin:
// docs/upstream.md)
void App::announce_cycle() {
    if (!announce_) return;
    const int64_t now = mono_ms();
    if (client_->is_connected()) {
        if (lost_since_ms_ >= 0 || !ever_connected_)
            LOGI("main", "Music Assistant connected%s", cycles_ ? " (after the mDNS cycle)" : "");
        ever_connected_ = true;
        lost_since_ms_ = -1;
        cycles_ = 0;
    } else if (lost_since_ms_ < 0) {
        if (ever_connected_) LOGI("main", "Music Assistant's connection lost");
        lost_since_ms_ = now;
        next_cycle_ms_ = now + (ever_connected_ ? 5000 : 20000);
    } else if (now >= next_cycle_ms_) {
        static constexpr int GAP_S[] = {60, 120, 300};
        LOGI("mdns", "not dialled for %lld s: the service withdrawn and announced again (docs/upstream.md)",
             static_cast<long long>((now - lost_since_ms_) / 1000));
        announce_->cycle(0);
        next_cycle_ms_ = now + GAP_S[cycles_ < 2 ? cycles_ : 2] * 1000LL;
        cycles_++;
    }
}

// The volume to state/volume 2 s after it last changed
void App::persist_volume() {
    const uint8_t v = player_listener_.vol.load();
    if (v == saved_volume_ && !volume_dirty_) return;
    if (v != saved_volume_) {
        saved_volume_ = v;
        volume_dirty_ = true;
        volume_changed_ms_ = mono_ms();
    } else if (mono_ms() - volume_changed_ms_ > 2000) {
        sl::fs::write_atomic(vol_path_, std::to_string(v) + "\n", 0644);
        volume_dirty_ = false;
    }
}

// The input's signal to the source role (present or absent), and with -v its level every 10 s
void App::source_signal() {
    if (!cap_ || !source_) return;
    bool p = cap_->signal_present();
    if (p != signal_present_) {
        signal_present_ = p;
        source_->set_signal(p ? SourceSignal::PRESENT : SourceSignal::ABSENT);
        LOGI("source", "signal %s (%.1f dBFS)", p ? "present" : "absent", cap_->level_dbfs());
    }
    if (const int64_t now = mono_ms(); opt_.verbose && now - last_level_log_ms_ > 10000) {
        LOGI("source", "level %.1f dBFS", cap_->level_dbfs());
        last_level_log_ms_ = now;
    }
}

std::vector<std::string> App::guarded_changes(const std::map<std::string, std::string>& form, std::string* err) {
    Settings t = cfg_;
    std::vector<std::string> g;
    for (const auto& k : settings_apply(t, form, err))
        if (const SettingDef* d = setting_def(k); d && d->guarded) g.push_back(k);
    return g;
}

std::string App::change_settings(const std::map<std::string, std::string>& form, bool* restart_out, bool vouched) {
    Settings t = cfg_;
    std::string err;
    auto changed = settings_apply(t, form, &err);
    if (!err.empty()) return err;
    if (!vouched && gates_ && cfg_.web_password.empty())
        for (const auto& k : changed)
            if (const SettingDef* d = setting_def(k); d && d->guarded)
                return k + ": changed only with the page's password, or with a press of the Link's action button";
    bool restart = false;
    for (const auto& k : changed) restart |= Settings::needs_restart(k);
    if (!changed.empty()) {
        if (!settings_save(t, settings_path_)) return "could not write settings.conf";
        cfg_ = t;
        cfg_changed_.store(true);
        if (std::find(changed.begin(), changed.end(), "update_key") != changed.end()) write_update_key();
        std::string list;
        for (const auto& k : changed) list += " " + k;
        LOGI("settings", "changed%s", list.c_str());
        if (restart) restart_for("new settings", 500);
    }
    if (restart_out) *restart_out = restart;
    return "";
}

void App::stop() {
    LOGI("main", "stopping");
    stopping_.store(true);          // no new test tone from here (the web server and Home Assistant still answer)
    press_join();                   // an action still running ends first: its scripts are cancelled (press_join)
    {
        std::lock_guard<std::mutex> l(tone_mu_);
        tone_join();
    }
    web_.reset();                   // first: its status handler reads the setup's state
    if (improv_) improv_->stop();   // the radio off, before the link it uses goes
    ble_.reset();
    improv_.reset();
    api_.reset();
    bt_.reset();                    // (its feeder writes to the output: stopped before it closes; after the API, whose
                                    // button reaches it)
    radio_.reset();
    if (cap_) cap_->stop();
    client_->stop();
    {
        std::lock_guard<std::mutex> l(out_mu_);
        out_->close();
        owner_.store(Owner::NONE);
    }
    hw_->leds_setup(0);
    hw_->leds_bt_pairing(false);
    hw_->leds_off();
}

// The log (the run script points stdout and stderr at <state>/log, appending): past 1 MB, copied to log.1 and the
// open file emptied, checked once a minute, so a long run does not fill userdata (the run script does the same at
// each start).  A line written between the copy and the truncation is lost
void App::rotate_log() {
    if (!ON_DEVICE) return;
    const int64_t now = mono_ms();
    if (now < next_log_check_ms_) return;
    next_log_check_ms_ = now + 60000;
    struct stat st {};
    if (fstat(STDERR_FILENO, &st) || !S_ISREG(st.st_mode) || st.st_size <= 1048576) return;
    const std::string log = opt_.state + "/log";
    const std::string all = sl::fs::read_tail(log, static_cast<size_t>(st.st_size));
    // (log.1 not written, a full disk: emptied all the same, or the log would grow and be read whole every minute)
    const bool kept = !all.empty() && sl::fs::write_atomic(log + ".1", all, 0600);
    if (ftruncate(STDERR_FILENO, 0) != 0) return;
    if (kept) LOGI("main", "log rotated (%lld bytes to log.1)", static_cast<long long>(st.st_size));
    else LOGW("main", "log emptied: log.1 could not be written (%lld bytes lost)", static_cast<long long>(st.st_size));
}
