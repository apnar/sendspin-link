// sendspin-link: what the settings page and Home Assistant show of the player, copied by the main loop (app.cpp)
// under the settings lock; the web and API threads only read it
#pragma once

#include <cmath>
#include <cstdint>
#include <string>

struct Status {
    bool connected = false, synced = false, playing = false, muted = false, signal = false, streaming = false;
    bool headphones = false;
    bool no_pcm = false;         // a digital input selected that carries no linear PCM (muted)
    uint32_t rate = 0;
    uint8_t bits = 0, volume = 0;
    float level = -120;
    float peak = -120;           // the line-in's highest sample in the last second, dBFS
    bool clipping = false;       // a sample at full scale in the last 2 s
    uint32_t clips = 0;          // periods with one, since the player started
    uint16_t delay_ms = 0;
    std::string input = "-";
    std::string iface;           // eth0, wlan0 ("" where link-net does not run)
    int wifi_signal = 0;         // dBm while on Wi-Fi
    float soc_temp = NAN;        // °C (mainline kernel)
    std::string wifi_security;   // WPA3, WPA2, Open while on Wi-Fi
    std::string bluetooth;       // Bluetooth audio for Home Assistant: Off, Ready, Pairing, Connected: <phone>, ...
    // since the daemon started: the output's underruns and stalls, the line-in's overruns and stalls
    uint32_t underruns = 0, out_stalls = 0, overruns = 0, in_stalls = 0;
};
