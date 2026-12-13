// sendspin-link: the Echo Link's own hardware (link_hw.h says what each part is and how it was found)
#include "link_hw.h"
#include "util/log.h"

#include "dac_volume.h"
#include "link_controls.h"
#include "util/clock.h"

#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

namespace {

// A switch input device's state: gpio-keys "optical-input" / "coaxial-input" (SW_LINEIN_INSERT) and
// "headphone-jack" (SW_HEADPHONE_INSERT) in the Link's device tree
bool plugged(int fd, int code = SW_LINEIN_INSERT) {
    if (fd < 0) return false;
    unsigned long sw[(SW_MAX + 8 * sizeof(long)) / (8 * sizeof(long))] = {};
    if (ioctl(fd, EVIOCGSW(sizeof sw), sw) < 0) return false;
    return sw[code / (8 * sizeof(long))] >> (code % (8 * sizeof(long))) & 1;
}

}  // namespace

LinkHw::LinkHw(int) { leds_.held_ms = [this] { return controls_.held_ms(); }; }

LinkHw::~LinkHw() {
    for (int fd : {opt_fd_, coax_fd_, hp_fd_})
        if (fd >= 0) ::close(fd);
}

void LinkHw::route_init() {
    // The plug switches, before the first look at the inputs (poll_input): without them a start counted the
    // headphones as plugged for a moment
    opt_fd_ = open_input_device("optical-input");
    coax_fd_ = open_input_device("coaxial-input");
    hp_fd_ = open_input_device("headphone-jack");
    // As Amazon's HAL leaves them after its first playback and capture (diffed on the Link, tinymix)
    ctl_.set_enum("CS42526 RXP GPO Mode Ctrl 1", "GPO Drive High");
    ctl_.set_enum("CS42526 RXP GPO Mode Ctrl 2", "GPO Drive High");
    ctl_.set_bool("O03 I05 Switch", true);
    ctl_.set_bool("O04 I06 Switch", true);
    ctl_.set_bool("O09 I03 Switch", true);
    ctl_.set_bool("O10 I04 Switch", true);
    ctl_.set_int("CS42526 ADC Gain", {23});
    apply_volume();
}


void LinkHw::set_output_options(bool line_fixed, int line_level_pct, int max_pct) {
    line_fixed_.store(line_fixed);
    line_level_.store(line_level_pct < 0 ? 0 : line_level_pct > 100 ? 100 : line_level_pct);
    max_volume_.store(max_pct < 1 ? 1 : max_pct > 100 ? 100 : max_pct);
    apply_volume();
}

void LinkHw::set_bass(const BassConfig& c) {
    {
        std::lock_guard<std::mutex> l(bass_mu_);
        bass_ = c;
    }
    apply_volume();
}

void LinkHw::set_volume(uint8_t volume, bool muted) {
    volume_.store(volume > 100 ? 100 : volume);
    muted_.store(muted);
    apply_volume();
}

void LinkHw::apply_volume() {
    dac::Inputs in;
    in.player_pct = muted_.load() ? 0.0 : volume_.load() * max_volume_.load() / 100.0;
    in.line_fixed = line_fixed_.load();
    in.line_pct = line_level_.load();
    in.headphones = headphones_.load();
    {
        std::lock_guard<std::mutex> l(bass_mu_);
        in.bass = bass_;
    }
    const dac::Levels o = dac::levels(in);
    ctl_.set_int("CS42526 Volume Control AOUT1", {o.aout1});
    ctl_.set_int("CS42526 Volume Control AOUT3", {o.aout3});
    if (on_sub_trim && sub_trim_.exchange(o.sub_trim) != o.sub_trim) on_sub_trim(o.sub_trim);
    ctl_.set_int("CS42526 Volume Control AOUT2", {o.aout2});
}

const char* LinkHw::name(Input i) {
    switch (i) {
        case Input::OPTICAL: return "optical";
        case Input::COAX: return "coax";
        default: return "RCA";
    }
}

bool LinkHw::poll_input() {
    auto now = std::chrono::steady_clock::now();
    if (now < next_poll_) return false;
    next_poll_ = now + std::chrono::seconds(1);

    // the headphone jack's switch (GPIO14); without it (a device tree without the switch) the headphone pair
    // follows the volume like the line outputs
    bool hp = hp_fd_ >= 0 ? plugged(hp_fd_, SW_HEADPHONE_INSERT) : true;
    if (hp != headphones_) {
        headphones_.store(hp);
        LOGI("output", "headphones %s", hp ? "plugged" : "unplugged");
        apply_volume();
    }

    Input want = Input::RCA;
    switch (mode_) {
        case InputMode::RCA: want = Input::RCA; break;
        case InputMode::OPTICAL: want = Input::OPTICAL; break;
        case InputMode::COAX: want = Input::COAX; break;
        case InputMode::AUTO: {
            // A plugged digital input before the RCA jacks (which have no plug detection); both plugged: the
            // priority setting's first
            bool opt = plugged(opt_fd_);
            bool coax = plugged(coax_fd_);
            if (opt && coax) want = coax_first_ ? Input::COAX : Input::OPTICAL;
            else if (opt) want = Input::OPTICAL;
            else if (coax) want = Input::COAX;
            break;
        }
    }
    if (input_set_ && want == input_) return false;
    apply_input(want);
    return true;
}

void LinkHw::apply_input(Input i) {
    if (i == Input::RCA) {
        ctl_.set_enum("CS8422 I2S Rxn Input Sel", "I2S Input");
    } else {
        ctl_.set_enum("CS8422 Rxn Input Sel", i == Input::OPTICAL ? "RX0" : "RX1");
        ctl_.set_enum("CS8422 I2S Rxn Input Sel", "Rxn Input");
    }
    ctl_.set_bool("CS8422 SDOUT1 Mute", false);    // the SRC's output, which the line-in capture records
    input_ = i;
    input_set_ = true;
    LOGI("input", "%s", name(i));
}
