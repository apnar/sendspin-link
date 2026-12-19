// sendspin-link: the LED animations as frames (link_leds.cpp plays them; tests/led_frames_test.cpp checks them
// against the README's table of the lights).  A frame is 13 bytes: the action button's three colours (blue, red,
// green), then the ten white LEDs around the knob by the driver's numbers
#pragma once

#include <cstdint>

enum class LedAnim { NONE, VOLUME, READY, CONNECTED, HOLD, RESET, REST, IDENTIFY, AUTHORIZED, VISUAL };

// The white LEDs in the ring's order, clockwise from 7 o'clock (an amplifier dial's minimum) round to 5 (its maximum;
// there are none at 6 and 12): the driver's LED numbers (echoux bytes 3..12) sit at 5, 3, 2, 1, 11, 10, 9, 8, 7, 4
// o'clock (seen on the Link: slot 9 is the odd one, at 4 o'clock)
inline constexpr int RING[10] = {8, 7, 6, 5, 4, 3, 2, 1, 9, 0};
enum { LED_BLUE = 0, LED_RED = 1, LED_GREEN = 2, LED_WHITE = 3 };   // byte offsets

struct LedInputs {
    uint8_t volume = 0;         // the volume bar's
    int held_ms = 0;            // the button held now (HOLD)
    int hold_full_ms = 1;       // ... and when the reset comes
    // REST, the resting state when one of these holds (else dark, or the status light).  The ring is what shows
    // (it faces the room); the button, on the back, says the same where it can
    int setup = 0;              // 1 offering the setup over Bluetooth, 2 a phone waits for the button
    bool confirm = false;       // the settings page waits for a press of the button
    bool bt_pairing = false;    // Bluetooth audio's pairing window is open (bt_audio.h)
    bool net_down = false;      // no network: no address on a live link (App::network_light)
    bool muted = false;         // the player muted
    bool connected_pending = false;   // READY ends in CONNECTED instead of the volume
    uint8_t status[3] = {0, 0, 0};    // the status light, red green blue (all 0: off): the button under the volume
                                      // bar and at rest (dim green while all is well, or the music's colour)
};

// What to do after a frame: draw it, or the animation ended and what comes next
enum class LedNext { DRAW, OFF, VOLUME, CONNECTED };

// Whether anything holds that REST shows
inline bool led_resting(const LedInputs& in) { return in.setup || in.confirm || in.bt_pairing || in.net_down || in.muted; }

// The frame of animation a at t ms since it started, into b (zeroed first)
LedNext led_frame(LedAnim a, long t, const LedInputs& in, uint8_t b[13]);

// The ring as a bar for a volume, filling clockwise: whole LEDs full, the last one dimmed by what is left over
void led_volume_bar(uint8_t volume, uint8_t b[13]);

// The visualizer (Music Assistant's loudness and beats, in time with the music): level, a softer bar for the
// loudness (0..65535); beat, the whole ring flashing on each beat and fading over 200 ms (since: ms since the beat,
// downbeat: brighter).  The button is left as the status light has it
void led_visual(bool beat_mode, uint16_t loudness, long since_beat_ms, bool downbeat, const uint8_t status[3], uint8_t b[13]);
// A frame folded into one RGB LED's red, green, blue (link_leds.h single_rgb): the button's colour where it has one,
// else the ring's average white, scaled by the brightness (pct)
void led_fold_rgb(const uint8_t* bytes, int n, int pct, uint8_t rgb[3]);
inline void led_status(const uint8_t status[3], uint8_t b[13]) { b[LED_RED] = status[0]; b[LED_GREEN] = status[1]; b[LED_BLUE] = status[2]; }
