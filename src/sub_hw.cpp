// sendspin-link: the Echo Sub's own hardware (sub_hw.h says what each part is)
#include "sub_hw.h"

#include "dac_volume.h"
#include "util/log.h"

SubHw::SubHw(int) : EchoBoard(*board_caps("sub"), true) {}

void SubHw::route_init() { apply_volume(); }

void SubHw::set_volume(uint8_t volume, bool muted) {
    volume_.store(volume > 100 ? 100 : volume);
    muted_.store(muted);
    apply_volume();
}

void SubHw::set_output_options(bool, int, int max_pct) {
    max_volume_.store(max_pct < 1 ? 1 : max_pct > 100 ? 100 : max_pct);
    apply_volume();
}

void SubHw::set_bass(const BassConfig& c) {
    level_db_.store(c.level_db);
    apply_volume();
}

// Silence before the volume goes down to it and after it comes up from it: never a moment louder than either.  The
// line out's analog gain is set once, the rest is the samples' (dac_volume.h woofer)
void SubHw::apply_volume() {
    std::lock_guard<std::mutex> l(mu_);
    if (!line_out_set_) {
        if (ctl_.set_int("Voice Amp Playback Volume", {dac::woofer::LINE_OUT_GAIN}))
            line_out_set_ = true;
        else if (!line_out_warned_) {
            LOGW("output", "the line out's gain could not be set (no \"Voice Amp Playback Volume\" on card 0)");
            line_out_warned_ = true;
        }
    }
    const auto o = dac::woofer::level(volume_.load() * max_volume_.load() / 100.0, muted_.load(), level_db_.load());
    // (silent_ only follows what the output was told: before the output is there, route_init, nothing was)
    const int silent = o.silent ? 1 : 0;
    if (silent && silent_ != 1 && on_silence) { on_silence(true); silent_ = 1; }
    if (!o.silent) {
        if (on_digital_att) on_digital_att(o.att);
        if (on_sub_trim) on_sub_trim(o.trim);
    }
    if (!silent && silent_ != 0 && on_silence) { on_silence(false); silent_ = 0; }
}
