// sendspin-link: the Echo Link's own hardware under the mainline kernel (the "echo-link" sound card, the AW9120
// LED driver and the input devices of the Link's device tree).
//
//   Routing: the AFE's capture interconnects (I03/I04 -> O09/O10, set by the card itself too) and the CS42526's
//            ADC gain; playback needs none (the HDMI memory interface feeds the TDM output directly).
//   Volume:  the CS42526's own attenuators, 0.5 dB a step (AOUT1..3, 255 = 0 dB): hardware, nothing lost in the
//            samples.  249 (-3 dB, Amazon's own setting) is our 100 %.  AOUT1 = the RCA outputs, AOUT2 = the
//            headphones (silent while nothing is plugged in), AOUT3 = no jack found.  The S/PDIF outputs (the
//            CS8406, on the TDM output's second data line with AOUT2) carry the stream as it is.
//   Inputs:  CS8422: its SRC takes the CS42526's ADC (the RCA jacks; "I2S Input") or its S/PDIF receiver
//            ("Rxn Input": RX0 optical, RX1 coax), converted to 48 kHz on SDOUT1 = the card's "Line In Capture".
//            Plug detection: the "optical-input" / "coaxial-input" switches (SW_LINEIN_INSERT); the RCA input
//            has none.  Headphones: the "headphone-jack" switch (SW_HEADPHONE_INSERT, GPIO14).
//   LEDs:    AW9120, /sys/class/leds/aw9120_led/echoux: "solid" + up to 13 bytes in hex (the action button's
//            three colours, then the ten white volume LEDs around the knob); brightness scales the white ones.
//   Controls: input devices "volumectrl@0" (the knob, a rotary encoder: smooth, no detents, REL_X -1/+1 per step,
//            +1 counter-clockwise; clockwise is up here) and "gpio-keys" (the action button, KEY_PLAYPAUSE).
//   Ring:    the driver's white LEDs 0..9 sit at 5, 3, 2, 1, 11, 10, 9, 8, 7, 4 o'clock (none at 6 and 12): drawn in
//            the ring's own order, clockwise from 7 (link_hw.cpp RING).
#pragma once

#include "crossover.h"

#include "alsa_ctl.h"

#include <atomic>
#include <functional>
#include <mutex>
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
    // The sub out (crossover.h): its level on AOUT3's volume, and the 3 dB the crossover pads its filtered paths by
    // made up on AOUT1 (the high-pass on) and AOUT3 (the sub on).  on_sub_trim (set once, before the first call)
    // hears the sub's gain AOUT3 could not give, in 0.5 dB steps, for the crossover to give digitally.
    void set_bass(const BassConfig& c);
    std::function<void(int)> on_sub_trim;

    // Main loop: the plug detects once a second; true when the input changed
    void set_input_mode(InputMode m) { mode_ = m; next_poll_ = {}; }
    void set_coax_first(bool c) { coax_first_ = c; next_poll_ = {}; }
    bool poll_input();
    Input input() const { return input_; }
    bool headphones() const { return headphones_; }
    static const char* name(Input i);

    // Main loop, never blocking (leds_tick draws the frame due, every call): the volume on the white LEDs for 2 s;
    // "ready" at start (the ring fills, flashes, fades, then the volume); "connected" (two quick pulses) when a
    // server's clock is first synced.  Before these, the LED driver pulses the button blue while the kernel starts.
    void leds_volume(uint8_t volume, bool now = true);   // now false: not over a running flourish
    void leds_ready(uint8_t volume);
    void leds_connected();
    void leds_tick();
    void leds_off();
    // The recovery hold: from 3 s held, the ring fills toward the reset at full_ms and the button blinks amber; then
    // leds_reset_done (three green flashes).  Ends by itself when the button is let go early.
    void leds_hold(int held_ms, int full_ms);
    void leds_reset_done();
    // Setting up from a phone (improv.cpp), under everything else as the ring's resting state: 1 offering the setup
    // (the button breathes blue, slowly), 2 a phone waits for the action button (the button pulses, a light runs
    // round the ring); 0 none.  Identify: the ring spins for 3 s.  Authorized: two green flashes of the button
    void leds_setup(int mode);
    void leds_identify();
    void leds_authorized();
    void set_led_brightness(int pct);          // the AW9120's global brightness, 0..100 % of its 255
    void set_led_volume(bool on) { led_volume_ = on; }   // off: no volume bar (the flourishes still play)

    // Knob and button, read by a thread of their own; the main loop takes what came
    bool start_controls();
    int take_knob() { return knob_.exchange(0); }
    int take_presses() { return presses_.exchange(0); }   // short presses, counted at release (under 2 s)
    int held_ms() const;                                   // how long the button has been down now, 0 if up
    bool take_long_hold(int ms);                           // once per hold, when it reaches ms (no press at release)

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
    std::mutex bass_mu_;
    BassConfig bass_;                    // (bass_mu_)
    std::atomic<int> sub_trim_{-1};      // the last trim told
    bool headphones_ = false;
    bool coax_first_ = false;
    bool led_volume_ = true;

    InputMode mode_ = InputMode::AUTO;
    Input input_ = Input::RCA;
    bool input_set_ = false;
    std::chrono::steady_clock::time_point next_poll_{};

    enum class Anim { NONE, VOLUME, READY, CONNECTED, HOLD, RESET, SETUP, IDENTIFY, AUTHORIZED };
    void leds_play(Anim a);
    Anim anim_ = Anim::NONE;
    std::chrono::steady_clock::time_point anim_start_{}, last_frame_{};
    uint8_t anim_volume_ = 0;
    int hold_ms_ = 0, hold_full_ms_ = 1;
    bool connected_pending_ = false;   // a "connected" that came during "ready": played after it
    int setup_ = 0;                    // leds_setup's mode: the resting state instead of dark
    uint8_t last_[13] = {};
    bool last_valid_ = false;

    std::thread controls_;
    std::atomic<bool> run_{false};
    int knob_fd_ = -1, keys_fd_ = -1;
    int opt_fd_ = -1, coax_fd_ = -1;    // the digital inputs' plug switches (mainline kernel)
    int hp_fd_ = -1;                    // the headphone jack's switch (mainline kernel)
    std::atomic<int> knob_{0};
    std::atomic<int> presses_{0};
    std::atomic<int64_t> down_at_ms_{0};   // the button's press time (steady clock), 0 while up
    std::atomic<bool> long_taken_{false};  // this hold reached the long-hold action: its release is no press
};
