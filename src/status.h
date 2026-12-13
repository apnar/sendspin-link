// sendspin-link: what the settings page and Home Assistant show of the player, copied by the main loop (app.cpp)
// under the settings lock; the web and API threads only read it
#pragma once

#include <cmath>
#include <cstdint>
#include <string>

struct Status {
    bool connected = false, synced = false, playing = false, muted = false, signal = false, streaming = false;
    bool headphones = false;
    uint32_t rate = 0;
    uint8_t bits = 0, volume = 0;
    float level = -120;
    uint16_t delay_ms = 0;
    std::string input = "-";
    std::string iface;           // eth0, wlan0 ("" where link-net does not run)
    int wifi_signal = 0;         // dBm while on Wi-Fi
    float soc_temp = NAN;        // °C (mainline kernel)
    std::string wifi_security;   // WPA3, WPA2, Open while on Wi-Fi
    std::string clock_source;    // "Home Assistant", "NTP" ("" where the daemon does not keep the clock)
};
