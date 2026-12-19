// sendspin-link: the board, the Echo's own hardware behind one interface.  make_board picks it when the daemon starts,
// from the device tree's compatible (the bootloader chose that tree from the ones appended to the kernel, by the
// same strings), so one image runs on every Echo it knows.
//
//   Board:      the mixer (volume, the outputs' options, the sub out's level), the inputs and their plug detects, the
//               LEDs and the controls.  Every method has a default that does nothing, so a board overrides what it has
//               and the main loop calls them all the same; what a board has is in caps(), for the parts that offer a
//               choice (settings, the page, Home Assistant's entities, the source role).
//   BoardCaps:  what a board has.  A capability that is off hides its settings and entities; their values are kept.
//   Boards:     link (the Echo Link: link_hw.h), sub (the Echo Sub: sub_hw.h), host (a PC's stand-ins: host_audio.h)
//               and none (an Echo whose tree names no board this build knows: the network, the player's protocol and
//               the page, no hardware).  --board names one instead of the device tree's (the host build takes link's
//               or sub's caps that way, for the page).
#pragma once

#include "crossover.h"

#include <cstdint>
#include <functional>
#include <string>

struct BoardCaps {
    const char* id;          // "link", "sub", "host", "none": --board, the page, the logs
    const char* model;       // "Echo Link": the default name, the page, Home Assistant's device model, Improv's
    const char* host;        // "echo-link": the default mDNS host name
    bool hardware;           // a board's own hardware (not a PC's stand-ins): its settings, entities and page sections
    bool inputs;             // line in (the source role): RCA, optical and coax, the input selector, the ADC's gain
    bool headphones;         // a headphone jack (and its "mutes the RCA outputs" option)
    bool line_out;           // line outputs with a fixed level option
    bool digital_out;        // S/PDIF outputs (their variable option)
    bool sub_out;            // the crossover (crossover.h): its sub channel on an output of its own, and the high-pass
    bool woofer;             // the speaker is a subwoofer: it plays the crossover's sub channel (the low-pass)
    bool knob;               // a volume knob
    bool ring;               // an LED ring: the volume shown, the visualizer, the button's colour
    bool ethernet;           // an Ethernet port
};

// The known boards' capabilities, by id ("link", "sub", "host", "none"); nullptr for any other
const BoardCaps* board_caps(const std::string& id);
// The board a device tree's compatible (its NUL-separated strings, /proc/device-tree/compatible) names: "link" for
// amzn,sapphire*, "sub" for amzn,pablo*, else "none"
std::string board_from_compatible(const std::string& compatible);

class Board {
public:
    enum class Input { RCA, OPTICAL, COAX };
    enum class InputMode { AUTO, RCA, OPTICAL, COAX };

    explicit Board(const BoardCaps& caps) : caps_(caps) {}
    virtual ~Board() = default;
    Board(const Board&) = delete;
    Board& operator=(const Board&) = delete;

    const BoardCaps& caps() const { return caps_; }

    // The mixer (link_hw.h has what each means on the Link)
    virtual void route_init() {}
    virtual void set_volume(uint8_t, bool) {}            // any thread
    virtual void set_output_options(bool /*line_fixed*/, int /*line_level_pct*/, int /*max_pct*/) {}
    virtual void set_adc_gain(int) {}
    virtual void set_bass(const BassConfig&) {}
    virtual void set_digital_out(bool) {}
    virtual void set_hp_mutes_rca(bool) {}
    // Set once, before the first set_bass or set_digital_out: the sub's gain the mixer could not give, and the
    // attenuation the output thread gives the digital outputs' samples
    std::function<void(int)> on_sub_trim;
    std::function<void(int)> on_digital_att;
    // Set once, before the first set_volume: the output's samples silenced or not (a board whose DAC has no mute it
    // can use: the Sub, alsa_output.h set_muted)
    std::function<void(bool)> on_silence;

    // The inputs (main loop)
    virtual void set_input_mode(InputMode) {}
    virtual void set_coax_first(bool) {}
    virtual bool poll_input() { return false; }          // true when the input changed
    virtual Input input() const { return Input::RCA; }
    virtual bool headphones() const { return false; }
    virtual bool digital_no_pcm() const { return false; }

    // The LEDs (main loop)
    virtual void leds_volume(uint8_t, bool /*now*/ = true) {}
    virtual void leds_ready(uint8_t) {}
    virtual void leds_connected() {}
    virtual void leds_tick() {}
    virtual void leds_off() {}
    virtual void leds_hold(int, int) {}
    virtual void leds_reset_done() {}
    virtual void leds_setup(int) {}
    virtual void leds_bt_pairing(bool) {}
    virtual void leds_confirm(bool) {}
    virtual void leds_muted(bool) {}
    virtual void leds_net_down(bool) {}
    virtual void leds_visual(bool, uint16_t, long, bool) {}
    virtual void leds_visual_off() {}
    virtual void leds_identify() {}
    virtual void leds_authorized() {}
    virtual void set_led_brightness(int) {}
    virtual void set_led_volume(bool) {}
    virtual void set_status_light(bool) {}
    virtual void leds_status_ok(bool) {}
    virtual void leds_status_music(int32_t) {}

    // The controls (main loop): false from start_controls when it has none
    virtual bool start_controls() { return false; }
    virtual int take_knob() { return 0; }
    virtual int take_presses() { return 0; }
    virtual int held_ms() const { return 0; }
    virtual bool take_long_hold(int) { return false; }

private:
    const BoardCaps& caps_;
};

const char* board_input_name(Board::Input i);   // "RCA", "optical", "coax"

struct SettingDef;
// The board has the hardware the setting is for (SettingDef::need)
bool board_offers(const BoardCaps& caps, const SettingDef& d);

// The board's id: --board's when it names one, else the device tree's (board_from_compatible) on an Echo, "host" on
// a PC
std::string resolve_board(const std::string& asked);
