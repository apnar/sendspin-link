// sendspin-link: the Echo Link's LEDs (the AW9120 driver: /sys/class/leds/aw9120_led/echoux, "solid" and up to 13
// bytes in hex; brightness scales the white ones).  The main loop plays animations (led_frames.h draws them),
// never blocking: tick() draws the frame due, every call.  Before this runs, the LED driver pulses the button blue
// while the kernel starts.
//
// One RGB LED instead (the Echo Sub's, the AW9110 driver: /sys/class/leds/sub:rgb, a multicolor LED): the same
// animations and states, each frame folded into the one colour (single_rgb): the button's colour where it has one,
// else the ring's white at its average level (so the volume bar is a white as bright as the volume), the ring's white
// scaled by the brightness setting as the AW9120 scales it
#pragma once

#include <chrono>
#include <cstdint>
#include <functional>

#include "led_frames.h"

class LinkLeds {
public:
    explicit LinkLeds(bool single_rgb = false) : single_(single_rgb) {}
    // How long the button has been held now (the HOLD animation follows it)
    std::function<int()> held_ms;

    void volume(uint8_t v, bool now = true);   // the volume bar for 2 s; now false: not over a running flourish
    void ready(uint8_t v);                     // at start: the ring fills, flashes, fades, then the volume
    void connected();                          // a server's clock first synced: two quick pulses
    void hold(int held_ms, int full_ms);       // the recovery hold: from 3 s the ring fills toward the reset
    void reset_done();                         // three green flashes
    // The resting states (led_frames.h REST), shown whenever nothing else plays
    void setup(int mode);                      // 1 offering the setup, 2 a phone waits; 0 none
    void confirm(bool on);                     // the page waits for a press
    void bt_pairing(bool on);                  // Bluetooth audio's pairing window open
    void muted(bool on);                       // the player muted
    void net_down(bool on);                    // no network address
    // The visualizer's frame (led_frames.h led_visual), drawn when nothing else shows: no animation, no resting
    // state.  visual_off(): back to dark (the status light) when it stops
    void visual(bool beat_mode, uint16_t loudness, long since_beat_ms, bool downbeat);
    void visual_off();
    void identify();                           // the ring spins for 3 s
    void authorized();                         // two green flashes of the button
    void tick();
    void off();                                // dark (or a resting state, or the status light)
    void set_brightness(int pct);              // the AW9120's global brightness, 0..100 % of its 255
    void set_show_volume(bool on) { show_volume_ = on; }   // off: no volume bar (the flourishes still play)
    // The status light: the button dim green while idle (and under the volume bar) when it is on and all is well
    void set_status_light(bool on);
    void set_status_ok(bool ok);
    // The music's colour for the button while it plays (0xRRGGBB, or -1: none): shown instead of the green, as dim
    void set_status_music(int32_t rgb);

private:
    void play(LedAnim a);
    void rest_changed();
    void update_status();
    bool write(const uint8_t* bytes, int n);
    bool write_rgb(const uint8_t* bytes, int n);
    bool single_ = false;
    bool rgb_on_ = false;           // the multicolor LED's brightness set to its full (once)

    LedAnim anim_ = LedAnim::NONE;
    std::chrono::steady_clock::time_point start_{}, last_frame_{};
    LedInputs in_;
    bool show_volume_ = true;
    bool status_on_ = false, status_ok_ = false;
    int32_t music_rgb_ = -1;
    int pct_ = 40;
    uint8_t last_[13] = {};
    bool last_valid_ = false;
};
