// The DAC volumes (src/dac_volume.h): the taper, the line outputs, the headphones, the sub's level and pad and the
// digital trim beyond the DAC's full scale.  Pinned to the values measured on the Link (volume 38 gives
// AOUT1 215 and AOUT3 221 with the sub on at 0 dB)
#include "dac_volume.h"

#include <cstdio>
#include <functional>
#include <string>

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

    // mute silences every output: a fixed line level and optical/coax too
    in = {};
    in.player_pct = 30;
    in.line_fixed = true;
    in.line_pct = 100;
    in.headphones = true;
    in.muted = true;
    o = dac::levels(in);
    check(o.aout1 == 0 && o.aout2 == 0 && o.aout3 == 0 && o.spdif_mute, "muted: the fixed RCA level and S/PDIF silent too");
    in.muted = false;
    o = dac::levels(in);
    check(!o.spdif_mute && o.digital_att == 0, "not muted, digital fixed: S/PDIF as it is");
    in.player_pct = 0;
    o = dac::levels(in);
    check(!o.spdif_mute && o.aout1 > 0, "volume 0, not muted: fixed S/PDIF plays on, as the fixed RCA output does");

    // optical/coax volume-controlled: the samples take the volume, the headphones' DAC stays calibrated
    in = {};
    in.player_pct = 50;
    in.headphones = true;
    in.digital_variable = true;
    o = dac::levels(in);
    check(o.digital_att == 24 && o.aout2 == dac::CAL, "digital variable at 50 %: -12 dB in the samples, AOUT2 calibrated");
    check(dac::CAL - o.digital_att == value(50), "the headphones as loud as before");
    in.player_pct = 100;
    o = dac::levels(in);
    check(o.digital_att == 0, "digital variable at 100 %: the samples as they are");
    in.player_pct = 0;
    o = dac::levels(in);
    check(o.digital_att == -1 && o.spdif_mute && o.aout2 == 0, "digital variable at 0 %: silent");
    in.player_pct = 50;
    in.headphones = false;
    o = dac::levels(in);
    check(o.aout2 == 0 && o.digital_att == 24, "headphones unplugged: AOUT2 muted, S/PDIF still follows");

    // headphones muting the RCA outputs (and the sub), when set
    in = {};
    in.player_pct = 50;
    in.headphones = true;
    in.hp_mutes_rca = true;
    in.bass.sub = BassConfig::LOWPASS;
    o = dac::levels(in);
    check(o.aout1 == 0 && o.aout3 == 0 && o.aout2 == value(50), "headphones in, set to mute RCA: RCA and sub silent, headphones play");
    in.line_fixed = true;
    o = dac::levels(in);
    check(o.aout1 == 0, "... a fixed RCA level too");
    in.headphones = false;
    o = dac::levels(in);
    check(o.aout1 > 0 && o.aout3 > 0, "headphones out: the RCA outputs back");

    // The Sub's woofer (dac::woofer): 100 % at 0 dB in the samples, the same taper, the sub level on top (the trim
    // above 0 dB), silence muted
    {
        using dac::woofer::level;
        check(level(100, false, 0).att == 0 && level(100, false, 0).trim == 0 && !level(100, false, 0).silent,
              "woofer: 100 % is 0 dB");
        check(level(50, false, 0).att == 24 && level(50, false, 0).trim == 0, "woofer: 50 % is -12 dB");
        check(level(100, false, 6).att == 0 && level(100, false, 6).trim == 12, "woofer: a +6 dB sub level is the trim");
        check(level(100, false, 40).trim == 24, "woofer: the sub level held to +12 dB");
        check(level(50, false, 6).att == 12 && level(50, false, 6).trim == 0, "woofer: -12 dB and +6 dB is -6 dB");
        check(level(1, false, -12).att == 184, "woofer: 1 % at -12 dB is -92 dB");
        check(level(0.0001, false, 0).att == dac::woofer::FLOOR_HALFDB, "woofer: the taper's bottom is -100 dB");
        check(level(0, false, 0).silent && level(80, true, 0).silent, "woofer: 0 % and muted are silence");
    }
    // The order SubHw tells the output in (dac::woofer::Teller): silence before going down to it, after coming up
    // from it, and nothing told until the output's hooks are set (the first call with them tells the silence too)
    {
        using dac::woofer::level;
        std::string log;
        const std::function<void(bool)> silence = [&](bool s) { log += s ? "S" : "s"; };
        const std::function<void(int)> att = [&](int a) { log += "a" + std::to_string(a); };
        const std::function<void(int)> trim = [&](int t) { log += "t" + std::to_string(t); };
        const std::function<void(bool)> no_silence;
        const std::function<void(int)> no_int;
        dac::woofer::Teller t;
        t.tell(level(100, false, 0), no_silence, no_int, no_int);
        check(log.empty(), "teller: nothing told before the hooks are set");
        t.tell(level(50, false, 0), silence, att, trim);
        check(log == "a24t0s", "teller: the first call tells the level, then the silence off");
        log.clear();
        t.tell(level(100, false, 0), silence, att, trim);
        check(log == "a0t0", "teller: a change of level alone");
        log.clear();
        t.tell(level(100, true, 0), silence, att, trim);
        check(log == "S", "teller: muted is silence, the level left as it was");
        log.clear();
        t.tell(level(25, false, 0), silence, att, trim);
        check(log == "a48t0s", "teller: unmuted, the new level before the silence comes off");
        log.clear();
        dac::woofer::Teller m;
        m.tell(level(0, false, 0), silence, att, trim);
        check(log == "S", "teller: a first call at 0 % tells the silence");
    }

    std::printf(fails ? "%d failed\n" : "all passed\n", fails);
    return fails ? 1 : 0;
}
