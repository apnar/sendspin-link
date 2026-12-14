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
// itself.  Setup from a phone: Improv over Bluetooth (improv; docs/setup-from-a-phone.md).
//
// Threads: the main loop (here: settings applied, status, controls, LEDs, announcements), the web page's, the ESPHome
// API's, the Bluetooth link's and Improv's, the audio output's and capture's, the controls' and sendspin-cpp's own.
// cfg_ and status_ are shared under cfg_mu_.
//
// Targets (CMake SL_TARGET): link (Linux on the Link: SL_LINK_HW, a static musl build), host (a PC: stand-ins for the
// hardware, for protocol tests against a real server)
#pragma once

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>

#include "clock_sync.h"
#include "esphome_api.h"
#include "file_persistence_provider.h"
#include "improv.h"
#include "ble_peripheral.h"
#include "mdns_responder.h"
#include "net_control.h"
#include "options.h"
#include "player_glue.h"
#include "settings.h"
#include "status.h"
#include "updater.h"
#include "web_ui.h"
#include "sendspin/client.h"
#include "sendspin/controller_role.h"
#include "sendspin/player_role.h"
#include "sendspin/source_role.h"

#ifdef SL_LINK_HW
#include "alsa_capture.h"
#include "alsa_output.h"
#include "link_hw.h"
using Hw = LinkHw;
using Output = AlsaOutput;
inline constexpr bool ON_LINK = true;
#else
#include "host_audio.h"
using Hw = HostHw;
using Output = HostOutput;
inline constexpr bool ON_LINK = false;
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
    void stop();

    // The main loop's parts (app.cpp): false from loop_once ends it
    bool loop_once();
    void apply_settings();
    void apply_hw(const Settings& c);
    void refresh_status();
    void publish_status();     // app_ha.cpp
    bool host_name_same();
    void controls();
    void announce_cycle();
    void persist_volume();
    void source_signal();

    // Shared by the page, Home Assistant and the button: checked, saved, applied by the main loop.  Under cfg_mu_;
    // the error text ("" = taken) and whether the daemon restarts for it
    std::string change_settings(const std::map<std::string, std::string>& form, bool* restart);
    std::string backup_file(bool secrets);
    void rotate_log();
    int64_t next_log_check_ms_ = 0;
    std::string restore_backup(const std::map<std::string, std::string>& form);
    EsphomeApi::State ha_state(uint32_t key);                         // app_ha.cpp
    void ha_command(uint32_t key, const EsphomeApi::State& v);        // app_ha.cpp
    std::string status_json();                                        // app_web.cpp
    std::string settings_json();                                      // app_web.cpp

    Options opt_;
    const std::string settings_path_, vol_path_;
    std::string mac_, node_;                 // Home Assistant's: the device MAC, the ESPHome node name

    std::mutex cfg_mu_;                      // cfg_, status_
    Settings cfg_;
    Status status_;
    std::atomic<bool> cfg_changed_{true};    // the main loop applies cfg_ (true: once at start)
    std::atomic<int64_t> forget_armed_until_{0};   // a press confirms forgetting Home Assistant's key until then
    std::atomic<int64_t> restart_at_{0};     // mono_ms to exit at, for init to start us again (0: none)

    ClockSync clock_{ON_LINK};
    NetControl net_;
    Hw hw_;
    std::unique_ptr<Output> out_;
    std::unique_ptr<AlsaCapture> cap_;
    std::unique_ptr<sendspin::SendspinClient> client_;
    sendspin::PlayerRole* player_ = nullptr;
    sendspin::ControllerRole* controller_ = nullptr;
    sendspin::SourceRole* source_ = nullptr;
    Player player_listener_;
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
    std::unique_ptr<Improv> improv_;
    std::unique_ptr<BlePeripheral> ble_;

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
