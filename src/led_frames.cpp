// sendspin-link: the LED animations as frames (led_frames.h)
#include "led_frames.h"

#include <cstring>

namespace {
uint8_t ramp(long t, long from, long to, int a, int b) {   // a -> b linearly over [from, to]
    if (t <= from) return static_cast<uint8_t>(a);
    if (t >= to) return static_cast<uint8_t>(b);
    return static_cast<uint8_t>(a + (b - a) * (t - from) / (to - from));
}
}  // namespace

void led_volume_bar(uint8_t volume, uint8_t b[13]) {
    double lit = volume / 10.0;
    for (int i = 0; i < 10; i++) {
        double part = lit - i;
        b[LED_WHITE + RING[i]] = part >= 1 ? 0xff : part > 0 ? static_cast<uint8_t>(0x20 + part * 0xdf) : 0;
    }
    if (volume == 0) b[LED_WHITE + RING[0]] = 0x10;    // a glimmer at 7 o'clock: at zero, not off
}

void led_visual(bool beat_mode, uint16_t loudness, long since_beat_ms, bool downbeat, const uint8_t status[3], uint8_t b[13]) {
    std::memset(b, 0, 13);
    if (beat_mode) {
        if (since_beat_ms >= 0 && since_beat_ms < 200) {
            const int top = downbeat ? 0x90 : 0x50;
            const auto v = static_cast<uint8_t>(top - top * since_beat_ms / 200);
            for (int i = 0; i < 10; i++) b[LED_WHITE + i] = v;
        }
    } else {
        double lit = loudness / 65535.0 * 10.0;
        for (int i = 0; i < 10; i++) {
            double part = lit - i;
            b[LED_WHITE + RING[i]] = part >= 1 ? 0x60 : part > 0 ? static_cast<uint8_t>(part * 0x60) : 0;
        }
    }
    led_status(status, b);
}

LedNext led_frame(LedAnim a, long t, const LedInputs& in, uint8_t b[13]) {
    std::memset(b, 0, 13);
    switch (a) {
        case LedAnim::VOLUME:
            if (t >= 2000) return LedNext::OFF;
            led_volume_bar(in.volume, b);
            led_status(in.status, b);   // the status light stays on under the bar
            break;
        case LedAnim::READY:
            // 0.5 s: the ring fills round, the button rising (teal); 0.2 s all bright; 0.6 s fading; then the volume
            if (t < 500) {
                for (int i = 0; i < 10; i++) b[LED_WHITE + RING[i]] = ramp(t, i * 50, i * 50 + 50, 0, 0xff);
                b[LED_BLUE] = b[LED_GREEN] = ramp(t, 0, 500, 0, 0x60);
            } else if (t < 700) {
                for (int i = 0; i < 10; i++) b[LED_WHITE + i] = 0xff;
                b[LED_BLUE] = b[LED_GREEN] = 0x60;
                b[LED_RED] = 0x30;
            } else if (t < 1300) {
                for (int i = 0; i < 10; i++) b[LED_WHITE + i] = ramp(t, 700, 1300, 0xff, 0);
                b[LED_BLUE] = b[LED_GREEN] = ramp(t, 700, 1300, 0x60, 0);
            } else {
                return in.connected_pending ? LedNext::CONNECTED : LedNext::VOLUME;
            }
            break;
        case LedAnim::CONNECTED:
            // two quick pulses of the whole ring and the button, then the volume, as after "ready"
            if (t >= 600) return LedNext::VOLUME;
            if (t < 120 || (t >= 260 && t < 380)) {
                for (int i = 0; i < 10; i++) b[LED_WHITE + i] = 0x50;
                b[LED_BLUE] = b[LED_GREEN] = 0x40;
            }
            break;
        case LedAnim::HOLD: {
            // let go before the reset: back to dark; else the ring fills from 3 s to the reset, the button blinks amber
            if (in.held_ms < 3000) return LedNext::OFF;
            int span = in.hold_full_ms - 3000 > 0 ? in.hold_full_ms - 3000 : 1;
            int lit = (in.held_ms - 3000) * 10 / span;
            for (int i = 0; i < 10 && i <= lit; i++) b[LED_WHITE + RING[i]] = 0x60;
            if ((t / 250) % 2 == 0) {
                b[LED_RED] = 0xff;
                b[LED_GREEN] = 0x40;
            }
            break;
        }
        case LedAnim::REST: {
            // The ring, by priority: the page waits for a press (all ten blink twice a second); a phone waits for the
            // button (a light runs round, clockwise, with a tail); Bluetooth pairing open (two lights opposite each
            // other circle anticlockwise, once round in 2 s); no network (alternate lights, a tick-tock once a second);
            // muted (the whole ring breathes, every 3 s)
            if (in.confirm) {
                if ((t / 250) % 2 == 0)
                    for (int i = 0; i < 10; i++) b[LED_WHITE + i] = 0x60;
            } else if (in.setup == 2) {
                int head = static_cast<int>((t / 120) % 10);
                b[LED_WHITE + RING[head]] = 0x60;
                b[LED_WHITE + RING[(head + 9) % 10]] = 0x20;
            } else if (in.bt_pairing) {
                const int head = 9 - static_cast<int>((t / 200) % 10);
                b[LED_WHITE + RING[head]] = 0x60;
                b[LED_WHITE + RING[(head + 5) % 10]] = 0x60;
            } else if (in.net_down) {
                const int odd = static_cast<int>((t / 1000) % 2);
                for (int i = odd; i < 10; i += 2) b[LED_WHITE + RING[i]] = 0x50;
            } else if (in.muted) {
                long ph = t % 3000;
                auto v = static_cast<uint8_t>(0x04 + (ph < 1500 ? ph : 3000 - ph) * 0x4c / 1500);
                for (int i = 0; i < 10; i++) b[LED_WHITE + i] = v;
            }
            // The button: purple blinks for the page, blue for the setup (a pulse a second while a phone waits, a slow
            // breath while it is offered), two quick blue blinks a second for Bluetooth pairing, else the status light
            if (in.confirm) {
                if ((t / 250) % 2 == 0) {
                    b[LED_RED] = 0x90;
                    b[LED_BLUE] = 0xff;
                }
            } else if (in.setup == 2) {
                long ph = t % 1000;
                b[LED_BLUE] = static_cast<uint8_t>(ph < 500 ? ph * 0xc0 / 500 : (1000 - ph) * 0xc0 / 500);
            } else if (in.bt_pairing) {
                const long ph = t % 1000;
                if (ph < 120 || (ph >= 240 && ph < 360)) b[LED_BLUE] = 0xc0;
            } else if (in.setup == 1) {
                long ph = t % 3000;
                b[LED_BLUE] = static_cast<uint8_t>(ph < 1500 ? ph * 0x50 / 1500 : (3000 - ph) * 0x50 / 1500);
            } else {
                led_status(in.status, b);
            }
            break;
        }
        case LedAnim::IDENTIFY: {
            // 3 s: a bright light spins round the ring, the button white
            if (t >= 3000) return LedNext::OFF;
            int head = static_cast<int>((t / 50) % 10);
            for (int k = 0; k < 4; k++) b[LED_WHITE + RING[(head + 10 - k) % 10]] = static_cast<uint8_t>(0xff >> (k * 2));
            b[LED_BLUE] = b[LED_RED] = b[LED_GREEN] = 0x80;
            break;
        }
        case LedAnim::AUTHORIZED:
            // two green flashes of the button
            if (t >= 700) return LedNext::OFF;
            if ((t / 175) % 2 == 0) b[LED_GREEN] = 0xff;
            break;
        case LedAnim::RESET:
            // three green flashes of the button and the ring, then dark
            if (t >= 900) return LedNext::OFF;
            if ((t / 150) % 2 == 0) {
                b[LED_GREEN] = 0xff;
                for (int i = 0; i < 10; i++) b[LED_WHITE + i] = 0x40;
            }
            break;
        case LedAnim::NONE:
        case LedAnim::VISUAL:   // (drawn by led_visual, not as an animation)
            return LedNext::OFF;
    }
    return LedNext::DRAW;
}

// A frame as the one LED's colour: the button's, or the ring's average white (led_frames.h's bytes)
void led_fold_rgb(const uint8_t* bytes, int n, int pct, uint8_t rgb[3]) {
    rgb[0] = rgb[1] = rgb[2] = 0;
    if (n < 3) return;
    if (bytes[LED_RED] || bytes[LED_GREEN] || bytes[LED_BLUE]) {
        rgb[0] = bytes[LED_RED];
        rgb[1] = bytes[LED_GREEN];
        rgb[2] = bytes[LED_BLUE];
        return;
    }
    int sum = 0;
    for (int i = LED_WHITE; i < n; i++) sum += bytes[i];
    const int w = n > LED_WHITE ? sum / (n - LED_WHITE) * pct / 100 : 0;
    rgb[0] = rgb[1] = rgb[2] = static_cast<uint8_t>(w);
}
