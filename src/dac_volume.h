// sendspin-link: the volumes the CS42526 DAC's three output pairs get (link_hw.cpp sets them), as a pure function so
// tests/dac_volume_test.cpp can check it without the hardware
#pragma once

#include <algorithm>
#include <cmath>
#include <functional>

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
    // The headphone / S/PDIF pair's samples (alsa_output.h set_digital_att): 0 as they are, n > 0 attenuated by n half
    // dB, -1 silent.  Only with a volume-controlled digital output
    int digital_att = 0;
    bool spdif_mute = false;   // the CS8406's mute: optical and coax silent
};

struct Inputs {
    double player_pct = 0;     // the player's volume scaled to the maximum, 0 when muted
    bool muted = false;        // the player muted: every output silent, fixed ones too
    bool line_fixed = false;   // the RCA outputs at their own level
    double line_pct = 100;     // that level
    bool headphones = false;   // plugged
    bool digital_variable = false;   // optical and coax follow the volume (else they carry the stream as it is)
    bool hp_mutes_rca = false; // headphones plugged in silence the RCA outputs and the sub
    BassConfig bass;
};

// AOUT1 and AOUT3: the line outputs, fixed at their own level when set so (an amplifier after them sets the volume);
// AOUT2 the headphones.  The sub out (crossover.h): the pad of the filtered paths is made up here, and the sub's level,
// in 0.5 dB steps up to the DAC's full scale; what AOUT3 cannot give goes to the crossover as a digital gain
//
// Optical and coax share the TDM output's second data line with the headphones (AOUT2): carried as they are by
// default, and silent (the CS8406's mute) while the player is muted.  Volume-controlled, the pair's samples take the
// volume (digital_att, the same half-dB steps below the calibrated 100 %) and AOUT2 stays at the calibrated level, so
// the headphones sound as they did, attenuated once
inline Levels levels(const Inputs& in) {
    Levels o;
    const long player = in.muted ? 0 : value(in.player_pct);
    const long line = in.muted || (in.hp_mutes_rca && in.headphones) ? 0 : in.line_fixed ? value(in.line_pct) : player;
    constexpr long PAD = 2 * BassConfig::PAD_DB;
    o.aout1 = line > 0 && in.bass.highpass_on() ? std::min(FULL, line + PAD) : line;
    o.aout3 = line;
    if (in.bass.sub != BassConfig::OFF && line > 0) {
        const long want = line + PAD + 2L * in.bass.level_db;
        o.aout3 = std::clamp(want, 1L, FULL);
        o.sub_trim = want > FULL ? static_cast<int>(want - FULL) : 0;
    }
    // (carried as they are, volume 0 leaves them playing, as it does a fixed RCA output; only mute silences them)
    o.spdif_mute = in.muted || (in.digital_variable && player == 0);
    if (in.digital_variable) {
        o.digital_att = player == 0 ? -1 : static_cast<int>(CAL - player);
        o.aout2 = in.headphones && player > 0 ? CAL : 0;
    } else {
        o.aout2 = in.headphones ? player : 0;
    }
    return o;
}

// The Echo Sub's woofer: the MT8167 internal codec's line out (kernel patch 2003), its analog gain left at Fire
// OS's +4 dB ("Voice Amp Playback Volume" 11 of 0..15, 2 dB steps: too coarse for a volume), so the volume is in the
// samples: an attenuation in half-dB steps (alsa_output.h set_digital_att, which the woofer's output glides to) and
// above 0 dB the crossover's trim (set_sub_trim), as the Link's sub out takes what its DAC cannot give.  The
// player's 100 % is 0 dB in the samples (a full-scale stream 3 dB under full scale after the crossover's pad, as the
// Link's outputs at 100 %); the sub level on top, up to +12 dB, only a level above 0 can clip.  The same 40 log10
// taper as value(), down to -100 dB; the player muted or at 0 % is silence in the samples (on_silence).
namespace woofer {

constexpr long LINE_OUT_GAIN = 11;     // "Voice Amp Playback Volume": +4 dB, the codec's (and Fire OS's) default
constexpr int FLOOR_HALFDB = 200;      // -100 dB: the taper's bottom

struct Level {
    int att = 0;           // set_digital_att: half dB down, 0 as they are
    int trim = 0;          // set_sub_trim: half dB up
    bool silent = true;    // the samples silenced (muted, or 0 %)
};

inline Level level(double player_pct, bool muted, int level_db) {
    Level o;
    o.silent = muted || player_pct <= 0;
    if (o.silent) return o;
    const double db = 40.0 * std::log10(std::min(player_pct, 100.0) / 100.0);
    const long half = std::lround(db * 2.0) + 2L * std::clamp(level_db, -12, 12);
    o.att = static_cast<int>(std::clamp(-half, 0L, static_cast<long>(FLOOR_HALFDB)));
    o.trim = static_cast<int>(std::clamp(half, 0L, 24L));
    return o;
}

// Telling the output a level (SubHw): silence before the level goes down to it and after it comes up from it, never
// a moment louder than either.  The hooks may be empty (the output not made yet): then nothing was told, and the
// first call with them set tells everything, the silence included.  Not thread-safe (SubHw holds its lock)
class Teller {
public:
    void tell(const Level& o, const std::function<void(bool)>& silence, const std::function<void(int)>& att,
              const std::function<void(int)>& trim) {
        const int s = o.silent ? 1 : 0;
        if (s && silent_ != 1 && silence) { silence(true); silent_ = 1; }
        if (!o.silent) {
            if (att) att(o.att);
            if (trim) trim(o.trim);
        }
        if (!s && silent_ != 0 && silence) { silence(false); silent_ = 0; }
    }

private:
    int silent_ = -1;   // the silence as last told (-1: not yet)
};

}  // namespace woofer

}  // namespace dac
