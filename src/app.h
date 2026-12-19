// sendspin-link: the daemon.  App owns every part and runs the main loop; main.cpp only reads the command line.
//
// Player role: decoded audio straight to ALSA at the stream's own rate (alsa_output), the CS42526's hardware volume
// (link_hw).  Source role: the selected input (RCA, optical, coax: link_hw) captured straight from ALSA (alsa_capture)
// and streamed to the server, Music Assistant's Sendspin Source plugin turning it into a Live Input; the input's level
// drives the signal-present report.  Controller role: the action button plays and pauses; the knob sets this player's
// volume, shown on the white LEDs.  Discovery: _sendspin._tcp through our own mDNS responder (mdns_responder), so the
// server dials our WebSocket; -s dials a known server as well.  Settings: settings.conf in the state folder and, on
// Linux, network.conf, both changed through the settings page the daemon serves itself (web_ui; docs/settings.md).
// Home Assistant: an ESPHome device (esphome_api; docs/home-assistant.md), through which Music Assistant pairs by
// itself.  Setup from a phone: Improv over Bluetooth (improv; docs/setup-from-a-phone.md).  Bluetooth audio from a
// phone (bt_audio, off by default): its own owner of the output.
//
// Threads: the main loop (here: settings applied, status, controls, LEDs, announcements), the web page's, the ESPHome
// API's, the Bluetooth link's and Improv's, the audio output's and capture's, the controls' and sendspin-cpp's own,
// and one for a page action confirmed with the button (press_worker_).
// cfg_ and status_ are shared under cfg_mu_.
//
// Targets (CMake SL_TARGET): link (Linux on an Echo: SL_DEVICE, a static musl build; the board, the Echo Link or
// another, chosen when it starts: board.h), host (a PC: stand-ins for the hardware, for protocol tests against a real
// server)
#pragma once

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "clock_sync.h"
#include "esphome_api.h"
#include "file_persistence_provider.h"
#include "improv.h"
#include "ble_peripheral.h"
#include "bt_audio.h"
#include "mdns_responder.h"
#include "net_control.h"
#include "options.h"
#include "util/proc.h"
#include "player_glue.h"
#include "settings.h"
#include "status.h"
#include "updater.h"
#include "util/text.h"
#include "web_ui.h"
#include "sendspin/client.h"
#include "sendspin/controller_role.h"
#include "sendspin/player_role.h"
#include "sendspin/source_role.h"

#include "board.h"
#ifdef SL_DEVICE
#include "alsa_capture.h"
#include "alsa_output.h"
using Output = AlsaOutput;
inline constexpr bool ON_DEVICE = true;    // Linux on an Echo; which one, and its hardware: hw_ (board.h)
#else
#include "host_audio.h"
using Output = HostOutput;
inline constexpr bool ON_DEVICE = false;
#endif

class App {
public:
    explicit App(Options o);
    ~App();
    App(const App&) = delete;
    App& operator=(const App&) = delete;

    // Until a signal, a restart for new settings or a new host name (init starts the daemon again); the exit code
    int run();
    static void quit();   // from a signal handler

private:
    // Start-up (app.cpp)
    void load_settings();
    void make_player();
    bool start_client();
    void start_api();     // app_ha.cpp
    void start_web();     // app_web.cpp
    void start_setup();   // app_setup.cpp
    // Set up: Home Assistant adopted the Link, the page has a password, or it has been on a network (the mark on
    // userdata): then a phone's setup, by Bluetooth or the access point, needs the action button
    bool is_set_up();
    void mark_online();
    // The setup access point (app_setup.cpp): an open Wi-Fi network the Link offers while it has none, its settings
    // page at 10.94.173.1 (a phone opens it as a captive portal), with a form that joins a Wi-Fi network
    void ap_tick();
    std::string setup_join(const std::map<std::string, std::string>& form);   // POST /api/setup/join
    bool ap_on_ = false;                         // (main loop; ap_flag_ its read for other threads)
    std::atomic<bool> ap_flag_{false}, ap_joining_{false};
    int64_t ap_offline_since_ms_ = -1, ap_online_since_ms_ = -1, ap_next_ms_ = 0;
    bool ap_adopted_ = false;                    // one left running by the last start looked for
    int64_t ap_started_ms_ = 0, ap_stop_sent_ms_ = -100000, ap_retry_ms_ = 0;
    std::atomic<int64_t> ap_authorized_until_ms_{0};   // a press for a join stays good until then
    static bool ap_running();                    // its wpa_supplicant (/run/wpa_ap.pid) runs
    std::string ap_name_;
    void stop();

    // The main loop's parts (app.cpp): false from loop_once ends it
    bool loop_once();
    void apply_settings();
    void apply_hw(const Settings& c);
    void refresh_status();
    void publish_status();     // app_ha.cpp
    bool host_name_same();
    void controls();
    void button_presses(int count, const std::string& button);   // a press, or two or three in a row
    void set_muted(bool m);
    bool group_playing() const;      // the server's group state; else audio in the last 1.5 s
    void network_light();
    void page_controls();                    // the main loop: what the page asked for (control_mu_)
    std::mutex control_mu_;
    std::vector<std::pair<std::string, int>> control_asked_;   // ("volume", 0..100), ("mute", 0), ...
    void announce_cycle();
    void persist_volume();
    void source_signal();

    // Shared by the page, Home Assistant and the button: checked, saved, applied by the main loop.  Under cfg_mu_;
    // the error text ("" = taken) and whether the daemon restarts for it
    // vouched: a page password or a press of the action button stands behind the change (or the gates are off: a PC
    // build): only then may a guarded setting change (SettingDef::guarded); otherwise such a change is an error
    std::string change_settings(const std::map<std::string, std::string>& form, bool* restart, bool vouched = false);
    // the guarded settings FORM would change (a dry run of the whole form; errors in *err)
    std::vector<std::string> guarded_changes(const std::map<std::string, std::string>& form, std::string* err);
    std::string backup_file(bool secrets);
    void rotate_log();
    int64_t next_log_check_ms_ = 0;
    std::string restore_backup(const std::map<std::string, std::string>& form);
    EsphomeApi::State ha_state(uint32_t key);                         // app_ha.cpp
    void ha_command(uint32_t key, const EsphomeApi::State& v);        // app_ha.cpp
    std::string status_json();                                        // app_web.cpp

    // The page's actions that hand over the Link (forgetting Home Assistant's key, installing or rolling back the
    // player, a factory reset): with no page password, on the Link, they wait for a press of the action button
    // (app_web.cpp).  One at a time, 30 s, at most three asked in ten minutes; a second one asked while one waits
    // cancels both (whoever pressed would not know which they confirm).  The button blinks purple while it waits
    struct PressWait {
        std::string what;                    // for the log and the page: "forget Home Assistant's key"
        std::function<std::string()> run;    // on the press, on press_worker_: its JSON answer for the page
        std::function<void()> dropped;       // not confirmed: expired or cancelled
        int64_t until = 0;
        uint32_t id = 0;
    };
    // Where the press gate applies: on the Link, and on a PC build under test (SL_TEST_GATES=1, whose press is the
    // file <state>/test-press, as /run/sendspin-link.press is the Link's), so the route tests can hold it to account
    const bool gates_ = ON_DEVICE || test_gates();
    static bool test_gates();
    std::string press_file() const;
    // always: the press even with a page password (the setup access point's join: its page needs none)
    std::string with_press(const std::string& what, std::function<std::string()> run, std::function<void()> dropped = {},
                           bool always = false);
    bool take_press();                       // the main loop: a press for the waiting action (true: taken)
    // An action run at once on press_worker_ (no press needed), followed like a confirmed one: {"ok", "job": id};
    // the page waits for press_done with that id
    std::string start_job(const std::string& what, std::function<std::string()> run,
                          const std::function<void()>& dropped = {});   // dropped: refused (an upload's file removed)
    void launch(std::unique_ptr<PressWait> p);   // under press_mu_: press_worker_ runs it
    void press_tick();                       // the main loop: a wait that ran out, and the light
    void press_status(sl::Json& j);          // status_json: "press" while waiting, "press_busy", "press_done"
    void press_join();                       // stop(): the action running
    std::mutex press_mu_;
    std::unique_ptr<PressWait> press_;
    uint32_t press_ids_ = 0, press_busy_ = 0, press_done_id_ = 0;
    std::string press_done_;                 // the last confirmed action's answer
    std::vector<int64_t> press_asked_;       // when actions were asked for, for the limit
    std::thread press_worker_;
    sl::proc::Cancel press_cancel_;          // the running action's scripts, killed at the stop (press_join)
    std::string settings_json(bool on_ap);                            // app_web.cpp (on_ap: asked from the setup network)

    Options opt_;
    const std::string settings_path_, vol_path_;
    std::string mac_, node_;                 // Home Assistant's: the device MAC, the ESPHome node name

    std::mutex cfg_mu_;                      // cfg_, status_
    Settings cfg_;
    Status status_;
    std::atomic<bool> cfg_changed_{true};    // the main loop applies cfg_ (true: once at start)
    std::atomic<int64_t> restart_at_{0};     // mono_ms to exit at, for init to start us again (0: none)
    // Why the player stops (string literals): written to /run at an orderly stop, read at the next start as the
    // "last restart" (none there: the first start since boot, or a crash)
    std::atomic<const char*> stop_reason_{"stopped (a reboot, or by hand)"};
    std::string start_reason_;
    void restart_for(const char* why, int64_t after_ms) {
        stop_reason_.store(why);
        restart_at_.store(sl::mono_ms() + after_ms);
    }
    // A reboot (into the other slot, after an update), once the page has had its answer
    std::atomic<int64_t> reboot_at_{0};
    void reboot_for(const char* why, int64_t after_ms) {
        stop_reason_.store(why);
        reboot_at_.store(sl::mono_ms() + after_ms);
    }
    std::string diagnostics();               // app_web.cpp: GET /api/diagnostics
    // root's authorized_keys, in the unit's configuration (on the Link the root's ~/.ssh/authorized_keys links to it)
    std::string ssh_keys_file() const { return opt_.state + "/config/ssh/authorized_keys"; }
    // where updates come from and how they are checked, from the settings (app_web.cpp: a key of your own is written
    // to config/update-key.pub for link-update)
    Updater::Source update_source();
    void write_update_key();   // config/update-key.pub as update_key says (removed when empty); under cfg_mu_

    // A test tone on the outputs while nothing plays (app.cpp): left, right, then 50 Hz for the sub
    std::string test_tone();
    void tone_run();
    void tone_join();
    std::mutex tone_mu_;                             // test_tone() whole: the page and Home Assistant may ask at once
    std::atomic<bool> tone_on_{false}, tone_abort_{false}, stopping_{false};
    std::atomic<bool> group_playing_now_{false};     // group_playing() as the main loop last saw it, for other threads

    // The output's one owner at a time: the stream from Music Assistant, the local monitor, the test tone, Bluetooth
    // audio.  Every configure, close, write and clear of out_ is made under out_mu_ by the owner; a new owner closes
    // the output first, so the old owner's buffered frames are dropped (and not reported to the library as the
    // stream's).  The main loop only ever try_locks it (a stream's write can hold it for its timeout)
    enum class Owner : uint8_t { NONE, STREAM, MONITOR, TONE, BLUETOOTH };
    std::mutex out_mu_;
    std::atomic<Owner> owner_{Owner::NONE};

    // The local monitor (app.cpp): the input straight to this Link's outputs, low latency, while the setting allows
    // and no stream from Music Assistant plays here
    void monitor_tick();
    int64_t mon_idle_since_ms_ = -1, mon_retry_ms_ = 0;

    // Bluetooth audio (app.cpp bt_tick): the newest wins.  A phone that starts while Music Assistant plays here
    // pauses it and takes the output (the stream's chunks are dropped until it stops: bt_block_stream_); a stream
    // that starts while the phone plays takes it back, and the phone is paused.  The local monitor yields to it
    void start_bluetooth();
    void bt_tick();
    void bt_take(bool pause_server);                // main loop, out_mu_ held
    std::string bluetooth_action(const std::map<std::string, std::string>& form);   // the page's /api/bluetooth
    std::atomic<uint32_t> bt_grant_{0};             // counts the output's grants to Bluetooth (bt_audio.h Hooks)
    std::atomic<bool> bt_block_stream_{false};
    std::atomic<bool> out_yield_{false};   // a phone takes the output: the stream lets go of out_mu_ meanwhile
    std::atomic<int> bt_volume_req_{-1};            // the phone's volume, for the main loop to apply
    bool bt_prev_ = false, bt_want_take_ = false, bt_paused_phone_ = false;
    int bt_vol_sent_ = -1;
    std::string syslog_applied_ = "\x01";    // the remote syslog last set (main loop)
    std::thread tone_thread_;

    ClockSync clock_{ON_DEVICE};
    NetControl net_;
    std::unique_ptr<Board> hw_;   // (made before anything that calls it; never null)
    std::unique_ptr<Output> out_;
    std::unique_ptr<AlsaCapture> cap_;
    bool capture_up_ = false;                // the line-in's PCM opened at start
    bool playback_up_ = false;               // the output's PCM there at start (playback_present)
    bool trial_failed_ = false;              // an update on trial gave up (Updater::confirm_if_due)
    // the parts an update must bring up to be kept: the settings page, Home Assistant's API and, on the Link, the
    // sound card's output (the device opens, or is busy).  Not the line-in: it may be off, and a capture that fails
    // for a reason the previous version shares must not make every update look broken
    bool parts_up() const {
        return (!opt_.web_port || web_) && (!opt_.esphome_port || api_) && (!ON_DEVICE || playback_up_);
    }
    static bool playback_present();
    std::unique_ptr<sendspin::SendspinClient> client_;
    sendspin::PlayerRole* player_ = nullptr;
    sendspin::ControllerRole* controller_ = nullptr;
    sendspin::SourceRole* source_ = nullptr;
    Player player_listener_;
    Controller controller_listener_;
    ClientEvents client_events_;
    Visual visual_;
    Colour colour_;                                 // the music's colour (button_color)
    std::atomic<bool> button_color_{false};         // the setting, as applied
    bool visual_on_ = false, visual_beat_ = false;   // the visualizer role added, and its mode (the setting, at start)
    void visual_tick();
    int presses_ = 0;                        // presses in a row, not acted on yet (two: next, three: previous)
    int64_t last_press_ms_ = 0;
    int64_t pause_check_ms_ = 0;             // a pause sent: the group should have stopped by then, else muted
    int64_t next_net_look_ms_ = 0, net_down_since_ms_ = -1;
    Source<AlsaCapture> source_listener_;
    Net net_provider_;
    std::unique_ptr<sendspin::FilePersistenceProvider> persist_;
    std::string client_id_, pairing_token_;

    std::unique_ptr<MdnsResponder> announce_;
    std::unique_ptr<EsphomeApi> api_;
    EsphomeApi* api_raw_ = nullptr;          // the same, for the API's own threads (ha_command)
    std::mutex mdns_txt_mu_;                 // mdns_esphome_txt_ is set after the API thread runs, which may call it
    std::function<void()> mdns_esphome_txt_;
    std::unique_ptr<WebUi> web_;
    std::unique_ptr<Updater> updater_;                // the page's updates (link-update)
    const int64_t started_ms_ = sl::mono_ms();        // for the update's trial: kept after a minute's run
    std::unique_ptr<BtRadio> radio_;                  // before its users (destroyed after them)
    std::unique_ptr<Improv> improv_;
    std::unique_ptr<BlePeripheral> ble_;
    std::unique_ptr<BtAudio> bt_;

    // The main loop's own state
    uint8_t saved_volume_ = 30;
    int64_t volume_changed_ms_ = 0;
    bool volume_dirty_ = false;
    int64_t next_status_ms_ = 0, next_host_check_ms_ = 0, last_level_log_ms_ = 0;
    bool signal_present_ = false, was_linked_ = false;
    bool ever_connected_ = false;            // since start: the announce cycle is for a lost connection
    int64_t lost_since_ms_ = -1, next_cycle_ms_ = 0;   // (-1: connected)
    int cycles_ = 0;
    // What Home Assistant was last sent of the status (publish_status)
    Status told_;
    bool told_any_ = false;
    int64_t level_told_ms_ = -100000, signal_told_ms_ = -100000, temp_told_ms_ = -100000;
    int signal_told_ = 0;
    int64_t next_time_ask_ms_ = 0;
    float temp_told_ = NAN;
    int64_t xruns_told_ms_ = -100000;
    uint32_t under_told_ = 0, over_told_ = 0;
};
