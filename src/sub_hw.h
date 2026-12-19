// sendspin-link: the Echo Sub's own hardware under the mainline kernel (the "echo-sub" sound card, the AW9110 LED
// driver, the action button; kernel/dts/mt8167-echo-sub.dts and docs/hardware.md say how each was found).
//
//   Output:  the DL1 memory interface into the AFE's internal-DAC back end and the MT8167's internal codec, whose line
//            out (the left DAC: mono) feeds the woofer's amplifier: 2 channels at 48 kHz, both the crossover's sub
//            (alsa_output.h Layout::WOOFER).  The amplifier's enable and mute are the sound card's own (kernel patch
//            3002: with the stream, in Fire OS's order).  Amazon's tree names a TLV320AIC32x4 too: Subs have none.
//   Volume:  in the samples (dac_volume.h woofer::level): the player's volume, its maximum and the sub level, as an
//            attenuation the output glides to and above 0 dB the crossover's trim; the line out's analog gain stays
//            at Fire OS's +4 dB.  Muted or at 0 %, silence in the samples (on_silence).
//   LEDs:    one RGB LED (link_leds.h single_rgb), the Link's animations folded into it.
//   Controls: the action button (link_controls.h; no knob).
#pragma once

#include "alsa_ctl.h"
#include "crossover.h"
#include "echo_board.h"

#include <atomic>
#include <cstdint>
#include <mutex>

class SubHw final : public EchoBoard {
public:
    explicit SubHw(int verbose);

    void route_init() override;                                // the volume as the settings have it
    void set_volume(uint8_t volume, bool muted) override;     // any thread
    // The player's 100 % played at max_pct (a woofer has no fixed-level output)
    void set_output_options(bool line_fixed, int line_level_pct, int max_pct) override;
    void set_bass(const BassConfig& c) override;              // the sub level

private:
    void apply_volume();

    AlsaCtl ctl_;
    std::mutex mu_;                    // apply_volume, from any thread
    std::atomic<uint8_t> volume_{100};
    std::atomic<bool> muted_{false};
    std::atomic<int> max_volume_{100}, level_db_{0};
    bool line_out_set_ = false;        // the line out's gain set (under mu_)
    bool line_out_warned_ = false;
    int silent_ = -1;                  // the silence as last told (-1: not yet; under mu_)
};
