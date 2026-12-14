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

// The CS8422 driver's format-detect file (/sys/bus/i2c/drivers/cs8422/<bus>-0010/pcm), "" without one
std::string find_pcm_file() {
    const char* dir = "/sys/bus/i2c/drivers/cs8422";
    DIR* d = opendir(dir);
    if (!d) return "";
    std::string found;
    while (dirent* e = readdir(d)) {   // NOLINT(concurrency-mt-unsafe): the main loop's alone, once
        std::string p = std::string(dir) + "/" + e->d_name + "/pcm";
        if (e->d_name[0] != '.' && access(p.c_str(), R_OK) == 0) { found = p; break; }
    }
    closedir(d);
    return found;
}

}  // namespace

LinkHw::LinkHw(int) { leds_.held_ms = [this] { return controls_.held_ms(); }; }

int LinkHw::read_pcm() const {
    if (pcm_path_.empty()) return -1;
    char c = 0;
    int fd = ::open(pcm_path_.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    ssize_t n = ::read(fd, &c, 1);
    ::close(fd);
    return n == 1 ? (c == '1' ? 1 : 0) : -1;
}

void LinkHw::set_digital_out(bool variable) {
    digital_variable_.store(variable);
    apply_volume();
}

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
    pcm_path_ = find_pcm_file();
    if (pcm_path_.empty()) LOGW("input", "no format detect from the S/PDIF receiver: digital inputs taken as PCM");
    // As Amazon's HAL leaves them after its first playback and capture (diffed on the Link, tinymix)
    ctl_.set_enum("CS42526 RXP GPO Mode Ctrl 1", "GPO Drive High");
    ctl_.set_enum("CS42526 RXP GPO Mode Ctrl 2", "GPO Drive High");
    ctl_.set_bool("O03 I05 Switch", true);
    ctl_.set_bool("O04 I06 Switch", true);
    ctl_.set_bool("O09 I03 Switch", true);
    ctl_.set_bool("O10 I04 Switch", true);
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
    std::lock_guard<std::mutex> vl(vol_mu_);
    dac::Inputs in;
    in.muted = muted_.load();
    in.player_pct = in.muted ? 0.0 : volume_.load() * max_volume_.load() / 100.0;
    in.line_fixed = line_fixed_.load();
    in.line_pct = line_level_.load();
    in.headphones = headphones_.load();
    in.digital_variable = digital_variable_.load();
    in.hp_mutes_rca = hp_mutes_rca_.load();
    {
        std::lock_guard<std::mutex> l(bass_mu_);
        in.bass = bass_;
    }
    const dac::Levels o = dac::levels(in);
    ctl_.set_int("CS42526 Volume Control AOUT1", {o.aout1});
    ctl_.set_int("CS42526 Volume Control AOUT3", {o.aout3});
    if (on_sub_trim && sub_trim_.exchange(o.sub_trim) != o.sub_trim) on_sub_trim(o.sub_trim);
    // the digital pair: its samples' attenuation before AOUT2 goes up, and after it goes down (no loud moment).  From
    // no attenuation to some with AOUT2 going up (optical/coax made volume-controlled, headphones in): the ~40 ms
    // already in the output's buffer are not attenuated, so they play out at the old AOUT2 level first
    const bool att_first = o.digital_att != 0;
    const bool from_unity = digital_att_.load() == 0;
    if (att_first && on_digital_att && digital_att_.exchange(o.digital_att) != o.digital_att) {
        on_digital_att(o.digital_att);
        if (from_unity && aout2_ >= 0 && o.aout2 > aout2_) std::this_thread::sleep_for(std::chrono::milliseconds(60));
    }
    ctl_.set_int("CS42526 Volume Control AOUT2", {o.aout2});
    aout2_ = o.aout2;
    if (!att_first && on_digital_att && digital_att_.exchange(o.digital_att) != o.digital_att) on_digital_att(o.digital_att);
    if (spdif_mute_ != static_cast<int>(o.spdif_mute)) {
        ctl_.set_bool("CS8406 Mute Switch", o.spdif_mute);
        spdif_mute_ = o.spdif_mute;
    }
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

    // The receiver's format detect: how long the selected digital input has carried no linear PCM
    const int pcm = read_pcm();
    if (input_ != Input::RCA && pcm == 0) no_pcm_s_++;
    else no_pcm_s_ = 0;

    Input want = Input::RCA;
    if (mode_ != InputMode::AUTO) trying_other_ = false;
    switch (mode_) {
        case InputMode::RCA: want = Input::RCA; break;
        case InputMode::OPTICAL: want = Input::OPTICAL; break;
        case InputMode::COAX: want = Input::COAX; break;
        case InputMode::AUTO: {
            // A plugged digital input before the RCA jacks (which have no plug detection); both plugged: the
            // priority setting's first
            bool opt = plugged(opt_fd_);
            bool coax = plugged(coax_fd_);
            Input digital = Input::RCA;
            if (opt && coax) digital = coax_first_ ? Input::COAX : Input::OPTICAL;
            else if (opt) digital = Input::OPTICAL;
            else if (coax) digital = Input::COAX;
            // Plugged but silent (a player that is off, or sending Dolby): the other plugged digital input is tried
            // for FALLBACK_S, then the RCA jacks, until the receiver hears PCM again.  It hears one input at a time:
            // with both plugged it is turned between them meanwhile (probe_sel_), so either one starting is found
            const Input other = digital == Input::OPTICAL && coax ? Input::COAX
                              : digital == Input::COAX && opt   ? Input::OPTICAL : Input::RCA;
            if (digital != fallback_from_) fallback_from_ = Input::RCA;
            if (digital == Input::RCA || (trying_other_ && other == Input::RCA)) trying_other_ = false;
            if (digital != Input::RCA && !trying_other_ && fallback_from_ == Input::RCA && input_ == digital &&
                no_pcm_s_ >= FALLBACK_S) {
                if (other != Input::RCA) {
                    trying_other_ = true;
                    LOGI("input", "%s: no PCM for %d s, trying %s", name(digital), FALLBACK_S, name(other));
                } else {
                    fallback_from_ = digital;
                    probe_sel_ = digital;
                    probe_ticks_ = 0;
                    LOGI("input", "%s: no PCM for %d s, the RCA jacks meanwhile", name(digital), FALLBACK_S);
                }
            } else if (trying_other_ && input_ == other && no_pcm_s_ >= FALLBACK_S) {
                trying_other_ = false;
                fallback_from_ = digital;
                ctl_.set_enum("CS8422 Rxn Input Sel", digital == Input::OPTICAL ? "RX0" : "RX1");   // listen there again
                probe_sel_ = digital;
                probe_ticks_ = 0;
                LOGI("input", "no PCM on either digital input: the RCA jacks meanwhile");
            } else if (fallback_from_ != Input::RCA && pcm == 1) {
                if (other != Input::RCA && probe_sel_ == other) {   // the other one started
                    LOGI("input", "%s: PCM", name(other));
                    trying_other_ = true;
                } else {
                    LOGI("input", "%s: PCM again", name(fallback_from_));
                }
                fallback_from_ = Input::RCA;
            } else if (fallback_from_ != Input::RCA && other != Input::RCA && ++probe_ticks_ >= 3) {
                // (the receiver needs a moment to lock: the next read is a second or more after the turn)
                probe_ticks_ = 0;
                probe_sel_ = probe_sel_ == other ? fallback_from_ : other;
                ctl_.set_enum("CS8422 Rxn Input Sel", probe_sel_ == Input::OPTICAL ? "RX0" : "RX1");
            }
            want = fallback_from_ != Input::RCA ? Input::RCA : trying_other_ ? other : digital;
            break;
        }
    }
    if (!input_set_ || want != input_) {
        apply_input(want);
        return true;
    }
    // A digital input with no PCM (2 s: a source starting locks well within it) muted at SDOUT1: silence for the
    // house, not noise; open again as soon as PCM is heard
    const bool mute = input_ != Input::RCA && no_pcm_s_ >= 2;
    if (mute != no_pcm_muted_) {
        ctl_.set_bool("CS8422 SDOUT1 Mute", mute);
        no_pcm_muted_ = mute;
        LOGI("input", "%s: %s", name(input_), mute ? "no PCM: muted" : "PCM: open");
    }
    return false;
}

void LinkHw::apply_input(Input i) {
    if (i == Input::RCA) {
        ctl_.set_enum("CS8422 I2S Rxn Input Sel", "I2S Input");
    } else {
        ctl_.set_enum("CS8422 Rxn Input Sel", i == Input::OPTICAL ? "RX0" : "RX1");
        ctl_.set_enum("CS8422 I2S Rxn Input Sel", "Rxn Input");
    }
    ctl_.set_bool("CS8422 SDOUT1 Mute", false);    // the SRC's output, which the line-in capture records
    no_pcm_muted_ = false;
    no_pcm_s_ = 0;
    input_ = i;
    input_set_ = true;
    LOGI("input", "%s", name(i));
}
