// The DAC volumes (src/dac_volume.h): the taper, the line outputs, the headphones, the sub's level and pad and the
// digital trim beyond the DAC's full scale.  Pinned to the values measured on the Link (2026-12-12: volume 38 gives
// AOUT1 215 and AOUT3 221 with the sub on at 0 dB)
#include "dac_volume.h"

#include <cstdio>

static int fails = 0;
static void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++fails;
}

int main() {
    using dac::value;
    check(value(0) == 0, "0 % is the DAC's mute");
    check(value(100) == dac::CAL, "100 % is the calibration point");
    check(value(50) == dac::CAL - 24, "50 % is -12 dB");
    check(value(10) == dac::CAL - 80, "10 % is -40 dB");
    check(value(0.0001) == 1, "tiny volumes stay above mute");

    dac::Inputs in;
    in.player_pct = 38;
    in.bass.sub = BassConfig::LOWPASS;
    auto o = dac::levels(in);
    check(o.aout1 == 215 && o.aout3 == 221 && o.aout2 == 0 && o.sub_trim == 0, "volume 38, sub on: 215 / 221 (measured)");

    in.bass.mains_highpass = true;
    o = dac::levels(in);
    check(o.aout1 == 221, "mains high-pass: the RCA pad made up too");
    in.bass.sub = BassConfig::OFF;
    o = dac::levels(in);
    check(o.aout1 == 215 && o.aout3 == 215, "sub off: no high-pass, AOUT3 follows the line");

    in = {};
    in.player_pct = 100;
    in.bass.sub = BassConfig::LOWPASS;
    in.bass.level_db = 12;
    o = dac::levels(in);
    check(o.aout3 == dac::FULL && o.sub_trim == (dac::CAL + 6 + 24) - dac::FULL, "+12 dB at full volume: the rest as trim");
    in.bass.level_db = -12;
    o = dac::levels(in);
    check(o.aout3 == dac::CAL + 6 - 24 && o.sub_trim == 0, "-12 dB: all on the DAC");

    in = {};
    in.player_pct = 0;
    in.bass.sub = BassConfig::LOWPASS;
    o = dac::levels(in);
    check(o.aout1 == 0 && o.aout3 == 0 && o.aout2 == 0, "muted: everything at the DAC's mute");

    in = {};
    in.player_pct = 30;
    in.line_fixed = true;
    in.line_pct = 100;
    in.headphones = true;
    o = dac::levels(in);
    check(o.aout1 == dac::CAL && o.aout2 == value(30), "fixed line level; the headphones follow the volume");
    in.headphones = false;
    o = dac::levels(in);
    check(o.aout2 == 0, "headphones unplugged: muted");

    std::printf(fails ? "%d failed\n" : "all passed\n", fails);
    return fails ? 1 : 0;
}
