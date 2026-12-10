// sendspin-link: the Echo Link's own hardware, found on a running Link (2026-12-09) and in Amazon's audio HAL
// (audio.primary.mt8167.so: applyAudioInputSettings, muteSRC), with nothing of Amazon's framework running.
//
//   Routing: the mixer settings Amazon's HAL leaves behind once it has played (they stay after it stops, only
//            "Playback State" follows playback): TDM to the CS42526's DACs, the CS42526's GPOs driven high, the
//            capture interconnects (I03/I04 -> O09/O10), the ADC's gain.
//   Volume:  the CS42526's own attenuators, 0.5 dB a step (AOUT1..3, 255 = 0 dB): hardware, nothing lost in the
//            samples.  Amazon's HAL sets 249 (-3 dB) and mutes AOUT2; 249 is our 100 %.  AOUT2 is taken to be the
//            headphone pair (unverified) and follows the volume only while ACCDET reports a plug.  The S/PDIF
//            outputs carry the stream as it is.
//   Inputs:  CS8422: its SRC takes the CS42526's ADC (the RCA jacks; "I2S Input") or its S/PDIF receiver
//            ("Rxn Input": RX0 optical, RX1 coax, as the HAL's applyAudioInputSettings picks them), converted to
//            48 kHz on SDOUT1 = card 0 PCM 2.  (The HAL itself takes the digital inputs from SDOUT2 at their own
//            rate; through the SRC they come at 48 kHz like the RCA input.  Not yet tried with a digital source.)
//            Plug detection: optical_input_plugged / coaxial_input_plugged; the RCA input has none.
//   LEDs:    AW9120, /sys/class/leds/aw9120_led/echoux: "solid" + up to 13 bytes in hex (the action button's
//            three colours, then the ten white volume LEDs around the knob).
//   Controls: input devices "volumectrl@0" (the knob: smooth, no detents, REL_X -1/+1 per step, +1 counter-
//            clockwise; clockwise is up here) and "gpio-keys" (the action button, KEY_HELP).
//   Ring:    the driver's white LEDs 0..9 sit at 5, 3, 2, 1, 11, 10, 9, 8, 7, 4 o'clock (none at 6 and 12): drawn in
//            the ring's own order, clockwise from 7 (link_hw.cpp RING).
#pragma once

#include "alsa_ctl.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <thread>

class LinkHw {
public:
    enum class Input { RCA, OPTICAL, COAX };
    enum class InputMode { AUTO, RCA, OPTICAL, COAX };

    explicit LinkHw(int verbose) : verbose_(verbose) {}
    ~LinkHw();
    LinkHw(const LinkHw&) = delete;
    LinkHw& operator=(const LinkHw&) = delete;

    void route_init();
    void set_volume(uint8_t volume, bool muted);       // any thread
    // Settings (main loop): the RCA outputs at a fixed level (percent of the calibrated 100 %) instead of the
    // player's volume; the player's 100 % played at max_pct (the headphones follow it, never fixed)
    void set_output_options(bool line_fixed, int line_level_pct, int max_pct);

    // Main loop: the plug detects once a second; true when the input changed
    void set_input_mode(InputMode m) { mode_ = m; next_poll_ = {}; }
    void set_coax_first(bool c) { coax_first_ = c; next_poll_ = {}; }
    bool poll_input();
    Input input() const { return input_; }
    bool headphones() const { return headphones_; }
    static const char* name(Input i);

    // Main loop, never blocking (leds_tick draws the frame due, every call): the volume on the white LEDs for 2 s;
    // "ready" at start (the ring fills, flashes, fades, then the volume); "connected" (two quick pulses) when a
    // server's clock is first synced.  The boot animation before these is the image's (tether stage0 "leds").
    void leds_volume(uint8_t volume, bool now = true);   // now false: not over a running flourish
    void leds_ready(uint8_t volume);
    void leds_connected();
    void leds_tick();
    void leds_off();
    void set_led_brightness(int pct);          // the AW9120's global brightness, 0..100 % of its 255
    void set_led_volume(bool on) { led_volume_ = on; }   // off: no volume bar (the flourishes still play)

    // Knob and button, read by a thread of their own; the main loop takes what came
    bool start_controls();
    int take_knob() { return knob_.exchange(0); }
    int take_presses() { return presses_.exchange(0); }

private:
    void apply_input(Input i);
    void apply_volume();
    void controls_run();
    bool leds_write(const uint8_t* bytes, int n);

    int verbose_;
    AlsaCtl ctl_;
    std::atomic<uint8_t> volume_{100};
    std::atomic<bool> muted_{false};
    std::atomic<bool> line_fixed_{false};
    std::atomic<int> line_level_{100}, max_volume_{100};
    bool headphones_ = false;
    bool coax_first_ = false;
    bool led_volume_ = true;

    InputMode mode_ = InputMode::AUTO;
    Input input_ = Input::RCA;
    bool input_set_ = false;
    std::chrono::steady_clock::time_point next_poll_{};

    enum class Anim { NONE, VOLUME, READY, CONNECTED };
    void leds_play(Anim a);
    Anim anim_ = Anim::NONE;
    std::chrono::steady_clock::time_point anim_start_{}, last_frame_{};
    uint8_t anim_volume_ = 0;
    bool connected_pending_ = false;   // a "connected" that came during "ready": played after it
    uint8_t last_[13] = {};
    bool last_valid_ = false;

    std::thread controls_;
    std::atomic<bool> run_{false};
    int knob_fd_ = -1, keys_fd_ = -1;
    int opt_fd_ = -1, coax_fd_ = -1;    // the digital inputs' plug switches (mainline kernel)
    int hp_fd_ = -1;                    // the headphone jack's switch (mainline kernel)
    std::atomic<int> knob_{0};
    std::atomic<int> presses_{0};
};
