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

LedNext led_frame(LedAnim a, long t, const LedInputs& in, uint8_t b[13]) {
    std::memset(b, 0, 13);
    switch (a) {
        case LedAnim::VOLUME:
            if (t >= 2000) return LedNext::OFF;
            led_volume_bar(in.volume, b);
            b[LED_GREEN] = in.status_green;   // the status light stays on under the bar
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
        case LedAnim::SETUP:
            // the resting state while the Link offers its setup over Bluetooth
            if (in.setup == 2) {
                long ph = t % 1000;                                   // the button pulses once a second
                b[LED_BLUE] = static_cast<uint8_t>(ph < 500 ? ph * 0xc0 / 500 : (1000 - ph) * 0xc0 / 500);
                int head = static_cast<int>((t / 120) % 10);          // a light runs round, clockwise, with a tail
                b[LED_WHITE + RING[head]] = 0x60;
                b[LED_WHITE + RING[(head + 9) % 10]] = 0x20;
            } else {
                long ph = t % 3000;                                   // the button breathes, slowly
                b[LED_BLUE] = static_cast<uint8_t>(ph < 1500 ? ph * 0x50 / 1500 : (3000 - ph) * 0x50 / 1500);
            }
            break;
        case LedAnim::CONFIRM:
            // the resting state while the settings page waits for a press: the button blinks purple, twice a second
            if ((t / 250) % 2 == 0) {
                b[LED_RED] = 0x90;
                b[LED_BLUE] = 0xff;
            }
            break;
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
            return LedNext::OFF;
    }
    return LedNext::DRAW;
}
