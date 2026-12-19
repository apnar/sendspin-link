// sendspin-link: the device's own settings, kept in files so they outlast a new rootfs or daemon.
//
//   <-d>/config/settings.conf  the daemon's: inputs, outputs, controls, LEDs, the web page's password.  KEY=value
//                           lines, written by the web page (web_ui) or by hand; a missing key keeps its default
//                           (the command line's, else the built-in one).  0600 in the 0700 config folder.
//   network.conf            Linux on the Link only (/data/sendspin-link/config/network.conf): the address, read by
//                           link-net at boot and changed through it (a change reverts unless confirmed).  The same
//                           KEY=value format, shell-sourceable.
//
// Settings that belong to Music Assistant stay there: where the line-in plays when its signal appears (the
// player's "source autostart target"), the sync delay (Sendspin's set_output_delay, stored by the library).
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

struct Settings {
    std::string name = "Echo Link";        // shown in Music Assistant                         (restart)
    std::string input = "auto";            // auto | rca | optical | coax
    std::string auto_priority = "optical"; // auto with both digital inputs plugged: optical | coax first
    bool line_in = true;                   // the source role at all                            (restart)
    std::string line_in_bits = "24";       // 24 | 16: the line-in's samples to Music Assistant (restart)
    std::string hires = "96";              // 96: 88.2/96 kHz offered where the kernel has them | 48: up to 48 kHz (restart)
    int line_in_gain = 8;                  // the ADC's gain on the RCA input, -15..15 dB (Amazon's: +8)
    std::string monitor = "off";           // off | no_server | idle: the input played on this Link directly
    bool bluetooth_audio = false;          // a phone may play to the Link over Bluetooth (bt_audio.h)
    int signal_threshold = -50;            // dBFS: above it the input has a signal
    int signal_hold = 3;                   // s below the threshold before the signal counts as gone
    std::string line_out = "variable";     // the RCA outputs: variable (the player's volume) | fixed
    int line_out_level = 100;              // % for fixed (100 = the DAC's calibrated level)
    std::string digital_out = "fixed";     // optical and coax: fixed (the stream as it is) | variable (the volume)
    int max_volume = 100;                  // %: the player's 100 % plays at this
    std::string sub_out = "lowpass";       // the SUB OUT jack: lowpass (the Link's crossover) | full (full range,
                                           // mono: the sub filters) | off
    int sub_crossover = 80;                // Hz, 40..200: the low-pass, and the mains' high-pass
    int sub_level = 0;                     // dB, -12..+12, the sub against the mains
    std::string sub_polarity = "normal";   // normal | inverted
    bool mains_highpass = false;           // the RCA outputs through the matching high-pass (sub on)
    int sub_delay = 0;                     // 0..10 ms, the sub's delay (placement)
    int bass = 0, treble = 0;              // -12..12 dB: shelves on the RCA outputs (100 Hz, 8 kHz)
    int balance = 0;                       // -100 (left) .. 100 (right), the RCA outputs
    bool rca_mono = false;                 // the RCA outputs in mono
    bool hp_mutes_rca = false;             // headphones plugged in silence the RCA outputs and the sub
    std::string syslog;                    // host[:port]: the log also to a syslog server (UDP); empty: off
    std::string visualizer = "off";        // off | level | beat: the music on the ring (restart)
    std::string startup_volume = "last";   // last | 0..100
    int knob_step = 2;                     // volume points per knob step
    std::string button = "play_pause";     // play_pause | mute | none (two presses: next, three: previous)
    std::string knob_target = "player";    // player | group: the knob sets this player's volume or its group's
    int led_brightness = 40;               // % (40: the 100 of 255 Amazon's LED HAL leaves)
    bool led_volume = true;                // show the volume on the ring when it changes
    bool status_light = false;             // the button dim green while all is well (Music Assistant connected)
    bool button_color = false;             // the button in the music's colour while it plays (the colour role)
    bool setup_ap = true;                  // the setup access point while the Link has no network (app_setup.cpp)
    std::string web_password;              // empty: no password
    std::string time_source = "auto";      // auto (Home Assistant while it is connected, else NTP) | ntp | ha
    bool improv = true;                    // offer the setup over Bluetooth (Improv) while there is no network
    // updates from GitHub (link-update): signatures checked (on: only a release signed by the release key
    // installs), the repository, and a key of your own in place of the project's (your own signed releases)
    bool update_verify = true;
    std::string update_repo;               // empty: the project's (Updater::DEFAULT_REPO)
    std::string update_key;

    // Fields that need the daemon restarted to take effect (settings_schema)
    static bool needs_restart(const std::string& key);
};

// Each setting once (settings_schema.cpp): its key in settings.conf and on the settings page, its type and limits,
// whether a change needs a restart, and its Home Assistant entity, if it has one.  settings_apply, settings_pairs,
// the entities, their states and their commands all go by this table; tests/settings_page_test checks the settings
// page against it
struct Choice { const char* value; const char* label; };   // label: Home Assistant's
struct SettingDef {
    enum Type : uint8_t {
        TEXT,          // 1..max printable characters (str)
        PASSWORD,      // 0..max printable characters, not trimmed (str)
        BOOL,          // on | off (flag)
        INT,           // lo..hi (num)
        CHOICE,        // one of choices' values (str)
        LAST_OR_INT,   // "last", or lo..hi (str)
        HOST,          // empty, or a host name or IPv4 address with an optional :port (str; hi: the length)
        REPO,          // a GitHub repository, owner/name (str; hi: the length)
        PUBKEY,        // empty, or a minisign public key: its base64 line, "RW..." (str; hi: the length)
    };
    const char* key;
    Type type;
    std::string Settings::*str = nullptr;
    int Settings::*num = nullptr;
    bool Settings::*flag = nullptr;
    int lo = 0, hi = 0;               // INT, LAST_OR_INT; TEXT and PASSWORD: hi is the length
    const char* range = nullptr;      // INT: the error's words for the range ("1 to 600 seconds")
    std::vector<Choice> choices;      // CHOICE
    bool restart = false;
    // decides what Install may put on the Link (where updates come from, how they are checked): changed only where a
    // page password or a press of the action button vouched for it (App::change_settings)
    bool guarded = false;
    // The hardware it is for (board.h board_offers): a board without it hides the setting on the page and in Home
    // Assistant, and keeps its value
    enum Need : uint8_t {
        ANY,
        INPUTS,        // line in: the source role and its inputs
        LINE_OUT,      // line outputs with a fixed level option (the RCA jacks)
        DIGITAL_OUT,   // S/PDIF outputs
        HEADPHONES,
        SUB_OUT,       // a sub out beside the main outputs
        CROSSOVER,     // the crossover's filter: a sub out, or a speaker that is the subwoofer
        STEREO,        // a pair of speakers or outputs (not a subwoofer)
        KNOB,
        RING,          // an LED ring
    };
    Need need = ANY;
    struct Ha {                       // Home Assistant's entity: none when key is 0
        uint32_t key = 0;
        const char* object_id = "";
        const char* name = "";
        const char* icon = "";
        const char* unit = "";
        const char* device_class = "";
        float step = 1;               // number
        int mode = 0;                 // number: 1 box, 2 slider
        bool hw = false;              // a board's own hardware only (not the PC build's stand-ins)
    } ha;
};
const std::vector<SettingDef>& settings_schema();
const SettingDef* setting_def(const std::string& key);
const SettingDef* setting_def(uint32_t ha_key);
std::string setting_get(const Settings& s, const SettingDef& d);   // as settings.conf keeps it

struct NetworkSettings {
    std::string hostname = "echo-link";    // also the mDNS name, <hostname>.local
    std::string address;                   // a.b.c.d/prefix; empty: DHCP
    std::string gateway, dns;
    std::string ntp = "pool.ntp.org";      // time servers, space-separated
    std::string connection = "auto";       // auto (Ethernet with a cable, else Wi-Fi) | ethernet | wifi
    std::string ipv6 = "on";               // on: the router's prefixes (SLAAC) beside IPv4 | off: IPv4 only
    std::string wifi_ssid;                 // the network's name, as bytes (kept hex in the file)
    std::string wifi_psk;                  // WPA2's 256-bit key, 64 hex digits; empty: an open network
    std::string wifi_pass;                 // the passphrase (kept hex in the file): WPA3's SAE needs it; empty when
                                           // a 64-digit key was given or for a network saved before WPA3
    std::string wifi_country = "US";       // regulatory country, ISO 3166 alpha-2: the channels and power allowed
};


// KEY=value files.  Values may be "double-quoted" (no escapes inside); blank lines and # comments are skipped.
std::map<std::string, std::string> conf_read(const std::string& path, bool* found = nullptr);
// Atomically (a temporary file renamed over it), with a header comment, mode as given
bool conf_write(const std::string& path, const std::vector<std::pair<std::string, std::string>>& kv,
                const char* header, unsigned mode);

// Apply KEY=value pairs onto settings, checking each; errors are appended to *errors.  Error lists (here and in
// network_apply): one error a line, no line end after the last.
// Unknown keys are errors.  Returns the keys that changed.
std::vector<std::string> settings_apply(Settings& s, const std::map<std::string, std::string>& kv,
                                        std::string* errors);
std::vector<std::pair<std::string, std::string>> settings_pairs(const Settings& s);
bool settings_load(Settings& s, const std::string& path);   // false only for a file that exists and is bad
bool settings_save(const Settings& s, const std::string& path);

// Form fields: hostname, mode (dhcp | static), address, gateway, dns, ntp, connection, ipv6, wifi_ssid, wifi_password
// (empty: the saved key, for the same network), wifi_open ("on": no password).  False with *errors on a bad one
bool network_apply(NetworkSettings& n, const std::map<std::string, std::string>& kv, std::string* errors);
std::vector<std::pair<std::string, std::string>> network_pairs(const NetworkSettings& n);
void network_load(NetworkSettings& n, const std::string& path);


// An error list on one line, for the log: "a; b"
std::string one_line(const std::string& errors);
