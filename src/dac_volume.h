// sendspin-link: the volumes the CS42526 DAC's three output pairs get (link_hw.cpp sets them), as a pure function so
// tests/dac_volume_test.cpp can check it without the hardware
#pragma once

#include <algorithm>
#include <cmath>

#include "crossover.h"

namespace dac {

constexpr long CAL = 249;    // Amazon's HAL: -3 dB of the DAC's full scale, our 100 %
constexpr long FULL = 255;   // the DAC's full scale; one step is 0.5 dB

// A volume in percent as the DAC's attenuator setting.  40 log10: 50 % = -12 dB, 25 % = -24 dB, 10 % = -40 dB,
// 1 % = -80 dB (a line output's usual taper; refine with a measured curve).  0 % is the DAC's mute (0)
inline long value(double pct) {
    if (pct <= 0) return 0;
    double db = 40.0 * std::log10(pct / 100.0);
    long v = CAL - std::lround(-db * 2.0);
    return v < 1 ? 1 : v;
}

struct Levels {
    long aout1 = 0;   // the RCA outputs
    long aout2 = 0;   // the headphones (and optical/coax beside them)
    long aout3 = 0;   // the sub out (its left channel)
    int sub_trim = 0; // half-dB steps the sub needs beyond the DAC's full scale: the crossover's digital gain
};

struct Inputs {
    double player_pct = 0;     // the player's volume scaled to the maximum, 0 when muted
    bool line_fixed = false;   // the RCA outputs at their own level
    double line_pct = 100;     // that level
    bool headphones = false;   // plugged
    BassConfig bass;
};

// AOUT1 and AOUT3: the line outputs, fixed at their own level when set so (an amplifier after them sets the volume);
// AOUT2 the headphones.  The sub out (crossover.h): the pad of the filtered paths is made up here, and the sub's level,
// in 0.5 dB steps up to the DAC's full scale; what AOUT3 cannot give goes to the crossover as a digital gain
inline Levels levels(const Inputs& in) {
    Levels o;
    const long player = value(in.player_pct);
    const long line = in.line_fixed ? value(in.line_pct) : player;
    constexpr long PAD = 2 * BassConfig::PAD_DB;
    o.aout1 = line > 0 && in.bass.highpass_on() ? std::min(FULL, line + PAD) : line;
    o.aout3 = line;
    if (in.bass.sub != BassConfig::OFF && line > 0) {
        const long want = line + PAD + 2L * in.bass.level_db;
        o.aout3 = std::clamp(want, 1L, FULL);
        o.sub_trim = want > FULL ? static_cast<int>(want - FULL) : 0;
    }
    o.aout2 = in.headphones ? player : 0;
    return o;
}

}  // namespace dac
