// sendspin-link: the command line (usage() lists it)
#pragma once

#include <string>

// The Linux root's level this player needs: its scripts (link-net, link-update, sendspin-link-run) and the commands
// the player calls in them.  The root says its own in /etc/sendspin-link/root (linux/overlay); link-update refuses to
// stage a player that needs more than the root has, and the page shows both.  Raise both together whenever the player
// starts to rely on something a root script gains (1: link-update failed, link-net ap on 10.94.173.0/28; 2: the A/B
// slots: link-update installs into the other slot and answers reboot=1, link-slot; 3: signed releases: link-update
// --repo/--key/--no-verify, check's signed=, fetch TAG URL SUMS [SIG], the userdata layout of /data/sendspin-link)
inline constexpr int ROOT_NEEDED = 3;
inline constexpr const char* ROOT_LEVEL_FILE = "/etc/sendspin-link/root";

struct Options {
    std::string name;                                     // (empty: the board's model, "Echo Link")
    std::string board;                                    // (empty: the device tree's; board.h)
    std::string state = "/data/sendspin-link";
    std::string server;                                   // also dial this server
    std::string input = "auto";
    std::string mdns_host;                                // (empty: the board's, "echo-link")
    std::string netconf = "/data/sendspin-link/config/network.conf";
    unsigned port;                                         // our WebSocket's (sendspin-cpp's default)
    unsigned web_port;                                     // 80 on the Link, 8080 on a PC
    unsigned esphome_port = 6053;
    double latency_ms = 0.3;
    int capdev = 1;
    int knob_step = 2;
    double threshold = -50.0;
    int verbose = 0;
    bool mdns = true;
    bool probe = false;
    Options();
};

// Parses argv into *o; false with *exit_code set when the program should end (-h, a bad option)
bool parse_options(int argc, char** argv, Options* o, int* exit_code);
