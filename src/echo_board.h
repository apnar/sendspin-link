// sendspin-link: what the Echos' boards share: the LEDs (link_leds.h: the Link's AW9120 ring and button, or one RGB
// LED) and the controls (link_controls.h: a knob where there is one, the action button), the Board's methods for
// them (board.h).  LinkHw (link_hw.h) and SubHw (sub_hw.h) are these with their mixers.
#pragma once

#include "board.h"
#include "link_controls.h"
#include "link_leds.h"

#include <cstdint>

class EchoBoard : public Board {
public:
    // The LEDs and the controls, for the main loop
    void leds_volume(uint8_t volume, bool now = true) override { leds_.volume(volume, now); }
    void leds_ready(uint8_t volume) override { leds_.ready(volume); }
    void leds_connected() override { leds_.connected(); }
    void leds_tick() override { leds_.tick(); }
    void leds_off() override { leds_.off(); }
    void leds_hold(int held_ms, int full_ms) override { leds_.hold(held_ms, full_ms); }
    void leds_reset_done() override { leds_.reset_done(); }
    void leds_setup(int mode) override { leds_.setup(mode); }
    void leds_bt_pairing(bool on) override { leds_.bt_pairing(on); }
    void leds_confirm(bool on) override { leds_.confirm(on); }
    void leds_muted(bool on) override { leds_.muted(on); }
    void leds_net_down(bool on) override { leds_.net_down(on); }
    void leds_visual(bool beat, uint16_t loudness, long since_beat_ms, bool downbeat) override {
        leds_.visual(beat, loudness, since_beat_ms, downbeat);
    }
    void leds_visual_off() override { leds_.visual_off(); }
    void leds_identify() override { leds_.identify(); }
    void leds_authorized() override { leds_.authorized(); }
    void set_led_brightness(int pct) override { leds_.set_brightness(pct); }
    void set_led_volume(bool on) override { leds_.set_show_volume(on); }
    void set_status_light(bool on) override { leds_.set_status_light(on); }
    void leds_status_ok(bool ok) override { leds_.set_status_ok(ok); }
    void leds_status_music(int32_t rgb) override { leds_.set_status_music(rgb); }
    bool start_controls() override { return controls_.start(); }
    int take_knob() override { return controls_.take_knob(); }
    int take_presses() override { return controls_.take_presses(); }
    int held_ms() const override { return controls_.held_ms(); }
    bool take_long_hold(int ms) override { return controls_.take_long_hold(ms); }

protected:
    // single_rgb: one RGB LED (link_leds.h)
    EchoBoard(const BoardCaps& caps, bool single_rgb) : Board(caps), leds_(single_rgb) {
        leds_.held_ms = [this] { return controls_.held_ms(); };
    }

    LinkLeds leds_;
    LinkControls controls_;
};
