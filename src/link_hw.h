// sendspin-link: the Echo Link's own hardware under the mainline kernel (the "echo-link" sound card, the AW9120
// LED driver and the input devices of the Link's device tree).
//
//   Routing: the AFE's capture interconnects (I03/I04 -> O09/O10, set by the card itself too) and the CS42526's
//            ADC gain; playback needs none (the HDMI memory interface feeds the TDM output directly).
//   Volume:  the CS42526's own attenuators, 0.5 dB a step (AOUT1..3, 255 = 0 dB): hardware, nothing lost in the
//            samples.  249 (-3 dB, Amazon's own setting) is our 100 %.  AOUT1 = the RCA outputs, AOUT2 = the
//            headphones (silent while nothing is plugged in), AOUT3 = the sub out (its left channel).  The S/PDIF
//            outputs (the CS8406, on the TDM output's second data line with AOUT2) carry the stream as it is, or
//            with the volume in the samples (dac_volume.h); muted with the player (the CS8406's mute).
//   Inputs:  CS8422: its SRC takes the CS42526's ADC (the RCA jacks; "I2S Input") or its S/PDIF receiver
//            ("Rxn Input": RX0 optical, RX1 coax), converted to 48 kHz on SDOUT1 = the card's "Line In Capture".
//            Plug detection: the "optical-input" / "coaxial-input" switches (SW_LINEIN_INSERT); the RCA input
//            has none.  The receiver's format detect (the CS8422 driver's sysfs "pcm", 1 while it hears linear
//            PCM): a digital input with none (no source, or Dolby/DTS) is muted at SDOUT1, so the house hears
//            silence and not noise; in automatic mode, after FALLBACK_S of it, the RCA jacks are used until PCM is
//            heard again.  Headphones: the "headphone-jack" switch (SW_HEADPHONE_INSERT, GPIO14).
//   LEDs:    link_leds.h (the AW9120 driver), their animations led_frames.h.
//   Controls: link_controls.h (the knob and the action button).
#pragma once

#include "board.h"
#include "crossover.h"

#include "alsa_ctl.h"
#include "link_controls.h"
#include "link_leds.h"

#include <atomic>
#include <functional>
#include <string>
#include <mutex>
#include <chrono>
#include <cstdint>
#include <thread>

class LinkHw final : public Board {
public:
    explicit LinkHw(int verbose);
    ~LinkHw() override;
    LinkHw(const LinkHw&) = delete;
    LinkHw& operator=(const LinkHw&) = delete;

    void route_init() override;                          // the mixer's routing; opens the plug switches
    void set_volume(uint8_t volume, bool muted) override;   // any thread
    // Settings (main loop): the RCA outputs at a fixed level (percent of the calibrated 100 %) instead of the
    // player's volume; the player's 100 % played at max_pct (the headphones follow it, never fixed)
    void set_output_options(bool line_fixed, int line_level_pct, int max_pct) override;
    void set_adc_gain(int db) override { ctl_.set_int("CS42526 ADC Gain", {db + 15, db + 15}); }   // -15..15 dB (0..30)
    // The sub out (crossover.h): its level on AOUT3's volume, and the 3 dB the crossover pads its filtered paths by
    // made up on AOUT1 (the high-pass on) and AOUT3 (the sub on).  on_sub_trim (set once, before the first call)
    // hears the sub's gain AOUT3 could not give, in 0.5 dB steps, for the crossover to give digitally.
    void set_bass(const BassConfig& c) override;
    // Optical and coax volume-controlled (else the stream as it is); on_digital_att (set once, before the first call)
    // hears the attenuation the output thread gives their samples (alsa_output.h set_digital_att)
    void set_digital_out(bool variable) override;
    void set_hp_mutes_rca(bool on) override { hp_mutes_rca_.store(on); apply_volume(); }

    // Main loop: the plug detects once a second; true when the input changed
    void set_input_mode(InputMode m) override { mode_ = m; next_poll_ = {}; }
    void set_coax_first(bool c) override { coax_first_ = c; next_poll_ = {}; }
    bool poll_input() override;
    Input input() const override { return input_; }
    bool headphones() const override { return headphones_.load(); }
    // A digital input selected and the receiver hearing no linear PCM (muted at SDOUT1); false on the RCA jacks
    bool digital_no_pcm() const override { return no_pcm_muted_; }
    static constexpr int FALLBACK_S = 5;

    // The LEDs (link_leds.h) and the controls (link_controls.h), for the main loop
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

private:
    void apply_input(Input i);
    void apply_volume();

    AlsaCtl ctl_;
    std::atomic<uint8_t> volume_{100};
    std::atomic<bool> muted_{false};
    std::atomic<bool> line_fixed_{false};
    std::atomic<int> line_level_{100}, max_volume_{100};
    std::mutex bass_mu_;
    BassConfig bass_;                    // (bass_mu_)
    std::atomic<int> sub_trim_{-1};      // the last trim told
    std::atomic<bool> digital_variable_{false};
    std::atomic<bool> hp_mutes_rca_{false};
    std::atomic<int> digital_att_{-2};   // the last attenuation told
    int spdif_mute_ = -1;                // the CS8406's mute as last set (-1: not yet)
    long aout2_ = -1;                    // AOUT2 as last set (-1: not yet; under vol_mu_)
    std::mutex vol_mu_;                  // apply_volume, from any thread
    std::atomic<bool> headphones_{false};   // (the main loop sets it; set_volume reads it from any thread)
    bool coax_first_ = false;

    InputMode mode_ = InputMode::AUTO;
    Input input_ = Input::RCA;
    bool input_set_ = false;
    std::chrono::steady_clock::time_point next_poll_{};
    int opt_fd_ = -1, coax_fd_ = -1;    // the digital inputs' plug switches
    int hp_fd_ = -1;                    // the headphone jack's switch
    std::string pcm_path_;              // the CS8422's sysfs pcm ("" without one: every digital input counts as PCM)
    int no_pcm_s_ = 0;                  // seconds the selected digital input has carried no PCM
    bool no_pcm_muted_ = false;         // SDOUT1 muted for it
    Input fallback_from_ = Input::RCA;  // automatic mode on the RCA jacks for want of PCM on this input (RCA: none)
    bool trying_other_ = false;         // the first digital input has no PCM: the other plugged one tried first
    // On the RCA jacks for want of PCM with both digital inputs plugged: the receiver (one input at a time) is turned
    // between them every 3 s, so a source starting on either is found
    Input probe_sel_ = Input::RCA;      // the digital input the receiver listens to meanwhile
    int probe_ticks_ = 0;
    int read_pcm() const;               // 1 PCM, 0 none, -1 unknown

    LinkLeds leds_;
    LinkControls controls_;
};
