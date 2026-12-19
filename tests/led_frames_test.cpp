// The LED animations (src/led_frames.cpp) against what the README's "The lights" table says they look like, and what
// a press of the action button does (src/button_logic.h)
#include <cstdio>

#include "button_logic.h"
#include "led_frames.h"

static int fails = 0;
static void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++fails;
}

static int whites(const uint8_t* b) {
    int n = 0;
    for (int i = 0; i < 10; i++) n += b[LED_WHITE + i] != 0;
    return n;
}

int main() {
    uint8_t b[13];
    LedInputs in;

    // the ring's order: every driver LED exactly once
    int seen = 0;
    for (int r : RING) seen |= 1 << r;
    check(seen == 0x3ff, "the ring covers all ten white LEDs once");

    // In use: the volume for 2 s from 7 o'clock, a glimmer at 0, then dark
    in.volume = 0;
    check(led_frame(LedAnim::VOLUME, 0, in, b) == LedNext::DRAW && b[LED_WHITE + RING[0]] == 0x10 && whites(b) == 1,
          "volume 0: a glimmer at 7 o'clock");
    in.volume = 50;
    led_frame(LedAnim::VOLUME, 0, in, b);
    check(whites(b) == 5 && b[LED_WHITE + RING[4]] == 0xff && b[LED_WHITE + RING[5]] == 0, "volume 50: half the ring, clockwise");
    in.volume = 100;
    led_frame(LedAnim::VOLUME, 0, in, b);
    check(whites(b) == 10, "volume 100: the whole ring");
    check(led_frame(LedAnim::VOLUME, 2000, in, b) == LedNext::OFF, "the volume shows for 2 s");
    check(b[LED_GREEN] == 0, "the status light off: no green under the bar");
    in.status[1] = 0x19;
    led_frame(LedAnim::VOLUME, 0, in, b);
    check(whites(b) == 10 && b[LED_GREEN] == 0x19 && !b[LED_BLUE] && !b[LED_RED],
          "the status light on: the button dim green under the volume bar");
    in.status[1] = 0;

    // Starting up: "ready" fills, flashes, fades in 1.3 s, then the volume (or "connected" if it came meanwhile)
    check(led_frame(LedAnim::READY, 600, in, b) == LedNext::DRAW && whites(b) == 10 && b[LED_BLUE] && b[LED_GREEN],
          "ready: the full ring and a teal button");
    check(led_frame(LedAnim::READY, 1300, in, b) == LedNext::VOLUME, "ready ends on the volume");
    in.connected_pending = true;
    check(led_frame(LedAnim::READY, 1300, in, b) == LedNext::CONNECTED, "ready ends on connected when it came meanwhile");
    in.connected_pending = false;
    check(led_frame(LedAnim::CONNECTED, 50, in, b) == LedNext::DRAW && whites(b) == 10 &&
              led_frame(LedAnim::CONNECTED, 200, in, b) == LedNext::DRAW && whites(b) == 0 &&
              led_frame(LedAnim::CONNECTED, 300, in, b) == LedNext::DRAW && whites(b) == 10,
          "connected: two pulses");
    check(led_frame(LedAnim::CONNECTED, 600, in, b) == LedNext::VOLUME, "connected ends on the volume");

    // The button held: nothing before 3 s; amber blinks and the ring fills to the reset at 10 s
    in.hold_full_ms = 10000;
    in.held_ms = 2000;
    check(led_frame(LedAnim::HOLD, 0, in, b) == LedNext::OFF, "held under 3 s: dark");
    in.held_ms = 3000;
    led_frame(LedAnim::HOLD, 0, in, b);
    check(whites(b) == 1 && b[LED_RED] == 0xff && b[LED_GREEN] == 0x40 && !b[LED_BLUE], "held 3 s: amber, one light");
    in.held_ms = 9999;
    led_frame(LedAnim::HOLD, 250, in, b);
    check(whites(b) == 10 && !b[LED_RED], "held near 10 s: the full ring, amber off between blinks");
    check(led_frame(LedAnim::RESET, 0, in, b) == LedNext::DRAW && b[LED_GREEN] == 0xff && whites(b) == 10 &&
              led_frame(LedAnim::RESET, 900, in, b) == LedNext::OFF,
          "reset done: green flashes, then dark");

    // The resting states (REST): the ring shows the major ones, the button what it can
    in.setup = 1;
    led_frame(LedAnim::REST, 1500, in, b);
    check(b[LED_BLUE] == 0x50 && whites(b) == 0 && !b[LED_GREEN], "setup offered: the button breathes blue, every 3 s");
    led_frame(LedAnim::REST, 0, in, b);
    check(b[LED_BLUE] == 0, "... from dark");
    in.setup = 2;
    led_frame(LedAnim::REST, 500, in, b);
    check(b[LED_BLUE] == 0xc0 && whites(b) == 2, "a phone waits: a 1 s blue pulse and a running light");
    in.setup = 0;
    in.bt_pairing = true;
    check(led_resting(in), "Bluetooth pairing is a resting state");
    led_frame(LedAnim::REST, 0, in, b);
    const bool opposite = whites(b) == 2 && b[LED_WHITE + RING[9]] && b[LED_WHITE + RING[4]];
    led_frame(LedAnim::REST, 200, in, b);
    check(opposite && b[LED_WHITE + RING[8]] && b[LED_WHITE + RING[3]] && whites(b) == 2,
          "Bluetooth pairing: two lights opposite each other circle anticlockwise");
    led_frame(LedAnim::REST, 50, in, b);
    const bool blink1 = b[LED_BLUE] != 0;
    led_frame(LedAnim::REST, 180, in, b);
    const bool gap = b[LED_BLUE] == 0;
    led_frame(LedAnim::REST, 300, in, b);
    check(blink1 && gap && b[LED_BLUE] && !b[LED_GREEN], "... and the button blinks blue twice a second");
    in.bt_pairing = false;
    in.confirm = true;
    check(led_frame(LedAnim::REST, 0, in, b) == LedNext::DRAW && b[LED_RED] && b[LED_BLUE] && !b[LED_GREEN] &&
              whites(b) == 10 && led_frame(LedAnim::REST, 300, in, b) == LedNext::DRAW && !b[LED_RED] && !b[LED_BLUE] &&
              whites(b) == 0 && led_frame(LedAnim::REST, 60000, in, b) == LedNext::DRAW,
          "the page waits for a press: the ring and the button (purple) blink twice a second, until it is over");
    in.confirm = false;
    in.net_down = true;
    led_frame(LedAnim::REST, 0, in, b);
    int first[10];
    for (int i = 0; i < 10; i++) first[i] = b[LED_WHITE + RING[i]] != 0;
    led_frame(LedAnim::REST, 1000, in, b);
    bool swapped = whites(b) == 5;
    for (int i = 0; i < 10; i++) swapped = swapped && (b[LED_WHITE + RING[i]] != 0) != first[i] && first[i] == (i % 2 == 0);
    check(swapped, "no network: alternate lights, swapping every second (a tick-tock)");
    in.muted = true;
    led_frame(LedAnim::REST, 0, in, b);
    check(whites(b) == 5, "no network shows over muted");
    in.net_down = false;
    led_frame(LedAnim::REST, 0, in, b);
    uint8_t lo = b[LED_WHITE];
    led_frame(LedAnim::REST, 1500, in, b);
    check(whites(b) == 10 && b[LED_WHITE] > lo && b[LED_WHITE] == b[LED_WHITE + 9], "muted: the whole ring breathes together");
    in.status[1] = 0x19;
    led_frame(LedAnim::REST, 0, in, b);
    check(b[LED_GREEN] == 0x19, "muted with the status light: the button stays dim green");
    in.status[1] = 0;
    in.muted = false;
    check(!led_resting(in), "nothing to show: no resting state");
    check(led_frame(LedAnim::AUTHORIZED, 0, in, b) == LedNext::DRAW && b[LED_GREEN] == 0xff && whites(b) == 0 &&
              led_frame(LedAnim::AUTHORIZED, 200, in, b) == LedNext::DRAW && b[LED_GREEN] == 0 &&
              led_frame(LedAnim::AUTHORIZED, 700, in, b) == LedNext::OFF,
          "press taken: two green flashes");
    check(led_frame(LedAnim::IDENTIFY, 0, in, b) == LedNext::DRAW && b[LED_BLUE] && b[LED_RED] && b[LED_GREEN] &&
              whites(b) == 4 && led_frame(LedAnim::IDENTIFY, 3000, in, b) == LedNext::OFF,
          "identify: a white button and a spinning light for 3 s");

    // The visualizer: a softer bar for the loudness; the whole ring on a beat, fading in 200 ms
    const uint8_t none[3] = {0, 0, 0}, green[3] = {0, 0x19, 0}, music[3] = {0x19, 0x08, 0x02};
    led_visual(false, 32768, -1, false, none, b);
    check(whites(b) == 5 && b[LED_WHITE + RING[0]] == 0x60 && b[LED_WHITE + RING[5]] == 0, "level: half the loudness, half the ring");
    led_visual(false, 0, -1, false, green, b);
    check(whites(b) == 0 && b[LED_GREEN] == 0x19, "level: silence dark, the status light kept");
    led_visual(false, 0, -1, false, music, b);
    check(b[LED_RED] == 0x19 && b[LED_GREEN] == 0x08 && b[LED_BLUE] == 0x02, "level: the music's colour on the button");
    led_visual(true, 0, 0, false, none, b);
    uint8_t beat0 = b[LED_WHITE];
    led_visual(true, 0, 150, false, none, b);
    check(whites(b) == 10 && beat0 == 0x50 && b[LED_WHITE] < beat0, "beat: the whole ring, fading");
    led_visual(true, 0, 0, true, none, b);
    check(b[LED_WHITE] == 0x90, "a downbeat brighter");
    led_visual(true, 0, 250, false, none, b);
    check(whites(b) == 0, "beat: dark again after 200 ms");

    // The button
    using A = ButtonAction;
    ButtonState st;
    st.state_known = st.can_pause = st.can_next = st.can_previous = true;
    check(button_action(1, "play_pause", st) == A::PLAY, "stopped: play");
    st.playing = true;
    check(button_action(1, "play_pause", st) == A::PAUSE, "playing: pause");
    check(button_action(2, "play_pause", st) == A::NEXT && button_action(3, "play_pause", st) == A::PREVIOUS &&
              button_action(5, "play_pause", st) == A::PREVIOUS, "two presses: next; three or more: previous");
    st.can_pause = st.can_next = false;
    check(button_action(1, "play_pause", st) == A::MUTE, "a live source (no pause): muted instead");
    check(button_action(2, "play_pause", st) == A::NOT_OFFERED, "no next offered: nothing");
    st.muted = true;
    check(button_action(1, "play_pause", st) == A::UNMUTE, "muted while playing: unmute");
    st.playing = false;
    check(button_action(1, "play_pause", st) == A::UNMUTE_AND_PLAY, "muted and stopped: unmute and play");
    check(button_action(1, "mute", st) == A::UNMUTE, "mute mode, muted: unmute");
    st.muted = false;
    check(button_action(1, "mute", st) == A::MUTE && button_action(2, "mute", st) == A::NOT_OFFERED, "mute mode: mute; next too");
    check(button_action(1, "none", st) == A::NONE && button_action(2, "none", st) == A::NONE, "none: nothing at all");
    ButtonState unknown;
    unknown.playing = true;
    check(button_action(1, "play_pause", unknown) == A::PAUSE, "no state from the server yet: pause is tried");

    // One RGB LED (the Sub): the button's colour where there is one, else the ring's average white by the brightness
    {
        uint8_t f[13] = {}, c[3];
        f[LED_BLUE] = 0x20;
        f[LED_WHITE] = 0xff;
        led_fold_rgb(f, 13, 40, c);
        check(c[0] == 0 && c[1] == 0 && c[2] == 0x20, "one LED: the button's colour (red, green, blue order)");
        uint8_t g[13] = {};
        led_volume_bar(50, g);
        led_fold_rgb(g, 13, 100, c);
        check(c[0] == c[1] && c[1] == c[2] && c[0] >= 0x70 && c[0] <= 0x80, "one LED: the volume bar as a white that bright");
        led_fold_rgb(g, 13, 0, c);
        check(c[0] == 0, "one LED: the white dark at brightness 0");
        led_fold_rgb(nullptr, 0, 40, c);
        check(c[0] == 0 && c[1] == 0 && c[2] == 0, "one LED: dark for an empty frame");
    }

    std::printf(fails ? "%d failed\n" : "all passed\n", fails);
    return fails ? 1 : 0;
}
