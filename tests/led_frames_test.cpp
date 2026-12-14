// The LED animations (src/led_frames.cpp) against what the README's "The lights" table says they look like
#include <cstdio>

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
    in.status_green = 0x19;
    led_frame(LedAnim::VOLUME, 0, in, b);
    check(whites(b) == 10 && b[LED_GREEN] == 0x19 && !b[LED_BLUE] && !b[LED_RED],
          "the status light on: the button dim green under the volume bar");
    in.status_green = 0;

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

    // Phone setup: slow blue breathing; with a phone waiting, a faster pulse and a light running round
    in.setup = 1;
    led_frame(LedAnim::SETUP, 1500, in, b);
    check(b[LED_BLUE] == 0x50 && whites(b) == 0 && !b[LED_GREEN], "setup offered: the button breathes blue, every 3 s");
    led_frame(LedAnim::SETUP, 0, in, b);
    check(b[LED_BLUE] == 0, "... from dark");
    in.setup = 2;
    led_frame(LedAnim::SETUP, 500, in, b);
    check(b[LED_BLUE] == 0xc0 && whites(b) == 2, "a phone waits: a 1 s blue pulse and a running light");
    check(led_frame(LedAnim::CONFIRM, 0, in, b) == LedNext::DRAW && b[LED_RED] && b[LED_BLUE] && !b[LED_GREEN] &&
              whites(b) == 0 && led_frame(LedAnim::CONFIRM, 300, in, b) == LedNext::DRAW && !b[LED_RED] && !b[LED_BLUE] &&
              led_frame(LedAnim::CONFIRM, 60000, in, b) == LedNext::DRAW,
          "the page waits for a press: the button blinks purple twice a second, the ring dark, until it is over");
    check(led_frame(LedAnim::AUTHORIZED, 0, in, b) == LedNext::DRAW && b[LED_GREEN] == 0xff && whites(b) == 0 &&
              led_frame(LedAnim::AUTHORIZED, 200, in, b) == LedNext::DRAW && b[LED_GREEN] == 0 &&
              led_frame(LedAnim::AUTHORIZED, 700, in, b) == LedNext::OFF,
          "press taken: two green flashes");
    check(led_frame(LedAnim::IDENTIFY, 0, in, b) == LedNext::DRAW && b[LED_BLUE] && b[LED_RED] && b[LED_GREEN] &&
              whites(b) == 4 && led_frame(LedAnim::IDENTIFY, 3000, in, b) == LedNext::OFF,
          "identify: a white button and a spinning light for 3 s");

    std::printf(fails ? "%d failed\n" : "all passed\n", fails);
    return fails ? 1 : 0;
}
