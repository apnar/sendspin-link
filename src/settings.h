// sendspin-link: the device's own settings, kept in files so they outlast a new rootfs or daemon.
//
//   <state>/settings.conf   the daemon's: inputs, outputs, controls, LEDs, the web page's password.  KEY=value
//                           lines, written by the web page (web_ui) or by hand; a missing key keeps its default
//                           (the command line's, else the built-in one).  0600 in the 0700 state folder.
//   network.conf            Linux on the Link only (/data/sendspin-linux/network.conf): the address, read by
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
    int signal_threshold = -50;            // dBFS: above it the input has a signal
    int signal_hold = 3;                   // s below the threshold before the signal counts as gone
    std::string line_out = "variable";     // the RCA outputs: variable (the player's volume) | fixed
    int line_out_level = 100;              // % for fixed (100 = the DAC's calibrated level)
    int max_volume = 100;                  // %: the player's 100 % plays at this
    std::string startup_volume = "last";   // last | 0..100
    int knob_step = 2;                     // volume points per knob step
    std::string button = "play_pause";     // play_pause | mute | none
    int led_brightness = 40;               // % (40: the 100 of 255 Amazon's LED HAL leaves)
    bool led_volume = true;                // show the volume on the ring when it changes
    std::string web_password;              // empty: no password

    // Fields that need the daemon restarted to take effect
    static bool needs_restart(const std::string& key) { return key == "name" || key == "line_in"; }
};

struct NetworkSettings {
    std::string hostname = "echo-link";    // also the mDNS name, <hostname>.local
    std::string address;                   // a.b.c.d/prefix; empty: DHCP
    std::string gateway, dns;
    std::string ntp = "pool.ntp.org";      // time servers, space-separated
};

// KEY=value files.  Values may be "double-quoted" (no escapes inside); blank lines and # comments are skipped.
std::map<std::string, std::string> conf_read(const std::string& path, bool* found = nullptr);
// Atomically (a temporary file renamed over it), with a header comment, mode as given
bool conf_write(const std::string& path, const std::vector<std::pair<std::string, std::string>>& kv,
                const char* header, unsigned mode);

// Apply KEY=value pairs onto settings, checking each; errors (one line per bad key) are appended to *errors.
// Unknown keys are errors.  Returns the keys that changed.
std::vector<std::string> settings_apply(Settings& s, const std::map<std::string, std::string>& kv,
                                        std::string* errors);
std::vector<std::pair<std::string, std::string>> settings_pairs(const Settings& s);
bool settings_load(Settings& s, const std::string& path);   // false only for a file that exists and is bad
bool settings_save(const Settings& s, const std::string& path);

bool network_apply(NetworkSettings& n, const std::map<std::string, std::string>& kv, std::string* errors);
std::vector<std::pair<std::string, std::string>> network_pairs(const NetworkSettings& n);
void network_load(NetworkSettings& n, const std::string& path);

// A JSON string literal, quoted and escaped
std::string json_str(const std::string& s);
