// sendspin-link: the Echo Link's own hardware (link_hw.h says what each part is and how it was found)
#include "link_hw.h"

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

int64_t steady_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

constexpr long AOUT_CAL = 249;  // Amazon's HAL: -3 dB of the DAC's full scale, our 100 %

int open_input(const char* want) {
    DIR* d = opendir("/dev/input");
    if (!d) return -1;
    int found = -1;
    while (dirent* e = readdir(d)) {
        if (std::strncmp(e->d_name, "event", 5) != 0) continue;
        std::string p = std::string("/dev/input/") + e->d_name;
        int fd = ::open(p.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
        if (fd < 0) continue;
        char name[64] = "";
        ioctl(fd, EVIOCGNAME(sizeof name - 1), name);
        if (std::strcmp(name, want) == 0) { found = fd; break; }
        ::close(fd);
    }
    closedir(d);
    if (found < 0) std::fprintf(stderr, "controls: no input device \"%s\"\n", want);
    return found;
}

// A switch input device's state: gpio-keys "optical-input" / "coaxial-input" (SW_LINEIN_INSERT) and
// "headphone-jack" (SW_HEADPHONE_INSERT) in the Link's device tree
bool plugged(int fd, int code = SW_LINEIN_INSERT) {
    if (fd < 0) return false;
    unsigned long sw[(SW_MAX + 8 * sizeof(long)) / (8 * sizeof(long))] = {};
    if (ioctl(fd, EVIOCGSW(sizeof sw), sw) < 0) return false;
    return sw[code / (8 * sizeof(long))] >> (code % (8 * sizeof(long))) & 1;
}

}  // namespace

LinkHw::~LinkHw() {
    run_.store(false);
    if (controls_.joinable()) controls_.join();
    if (knob_fd_ >= 0) ::close(knob_fd_);
    if (keys_fd_ >= 0) ::close(keys_fd_);
    if (opt_fd_ >= 0) ::close(opt_fd_);
    if (coax_fd_ >= 0) ::close(coax_fd_);
    if (hp_fd_ >= 0) ::close(hp_fd_);
}

void LinkHw::route_init() {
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

void LinkHw::set_led_brightness(int pct) {
    // The white LEDs are scaled by the AW9120's global brightness (0..255); the driver starts at 0 (the settings'
    // default 40 % is the 100 Amazon's own software used)
    pct = pct < 0 ? 0 : pct > 100 ? 100 : pct;
    if (FILE* f = std::fopen("/sys/class/leds/aw9120_led/brightness", "w")) {
        std::fprintf(f, "%d", (pct * 255 + 50) / 100);
        std::fclose(f);
    }
}

void LinkHw::set_output_options(bool line_fixed, int line_level_pct, int max_pct) {
    line_fixed_.store(line_fixed);
    line_level_.store(line_level_pct < 0 ? 0 : line_level_pct > 100 ? 100 : line_level_pct);
    max_volume_.store(max_pct < 1 ? 1 : max_pct > 100 ? 100 : max_pct);
    apply_volume();
}

void LinkHw::set_bass(const BassConfig& c) {
    bass_.store(static_cast<uint32_t>(c.sub) | static_cast<uint32_t>((c.level_db + 64) & 0x7f) << 2 |
                (c.highpass_on() ? 1u << 9 : 0));
    apply_volume();
}

void LinkHw::set_volume(uint8_t volume, bool muted) {
    volume_.store(volume > 100 ? 100 : volume);
    muted_.store(muted);
    apply_volume();
}

namespace {
// A volume in percent as the DAC's attenuator setting.  40 log10: 50 % = -12 dB, 25 % = -24 dB, 10 % = -40 dB,
// 1 % = -80 dB (a line output's usual taper; refine with a measured curve).  0 % is the DAC's mute (0)
long aout_value(double pct) {
    if (pct <= 0) return 0;
    double db = 40.0 * std::log10(pct / 100.0);
    long value = AOUT_CAL - std::lround(-db * 2.0);
    return value < 1 ? 1 : value;
}
}  // namespace

void LinkHw::apply_volume() {
    // The player's volume, scaled to the maximum setting; muted is 0 whatever the scale
    double v = muted_.load() ? 0.0 : volume_.load() * max_volume_.load() / 100.0;
    long player = aout_value(v);
    // AOUT1 and AOUT3: the line outputs (AOUT1 the RCA jacks, AOUT3's left channel the sub out), fixed at their
    // own level when set so (an amplifier after them sets the volume); AOUT2 the headphones
    long line = line_fixed_.load() ? aout_value(line_level_.load()) : player;
    // the sub out (crossover.h): the pad of the filtered paths made up here, and the sub's level, in 0.5 dB steps up
    // to the DAC's full scale (255); what AOUT3 cannot give goes to the crossover as a digital gain
    const uint32_t b = bass_.load();
    const int sub = static_cast<int>(b & 3), level = static_cast<int>(b >> 2 & 0x7f) - 64;
    const bool hp = b >> 9 & 1;
    constexpr long PAD = 2 * BassConfig::PAD_DB, FULL = 255;
    long aout1 = line > 0 && hp ? std::min(FULL, line + PAD) : line;
    long aout3 = line, trim = 0;
    if (sub != BassConfig::OFF && line > 0) {
        const long want = line + PAD + 2 * level;
        aout3 = want > FULL ? FULL : want < 1 ? 1 : want;
        trim = want > FULL ? want - FULL : 0;
    }
    ctl_.set_int("CS42526 Volume Control AOUT1", {aout1});
    ctl_.set_int("CS42526 Volume Control AOUT3", {aout3});
    if (on_sub_trim && sub_trim_.exchange(static_cast<int>(trim)) != trim) on_sub_trim(static_cast<int>(trim));
    ctl_.set_int("CS42526 Volume Control AOUT2", {headphones_ ? player : 0L});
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
        headphones_ = hp;
        std::fprintf(stderr, "output: headphones %s\n", hp ? "plugged" : "unplugged");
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
    std::fprintf(stderr, "input: %s\n", name(i));
}

bool LinkHw::leds_write(const uint8_t* bytes, int n) {
    int fd = ::open("/sys/class/leds/aw9120_led/echoux", O_WRONLY | O_CLOEXEC);
    if (fd < 0) return false;
    char buf[8 + 2 * 13] = "solid ";
    size_t len = 6;
    for (int i = 0; i < n; i++) len += std::snprintf(buf + len, sizeof buf - len, "%02x", bytes[i]);
    if (n == 0) buf[len++] = '0';
    bool ok = ::write(fd, buf, len) == static_cast<ssize_t>(len);
    ::close(fd);
    return ok;
}

namespace {

// The white LEDs in the ring's order, clockwise from 7 o'clock (an amplifier dial's minimum) round to 5 (its
// maximum; there are none at 6 and 12): the driver's LED numbers (echoux bytes 3..12) sit at 5, 3, 2, 1, 11, 10,
// 9, 8, 7, 4 o'clock (seen on the Link, 2026-12-09: slot 9 is the odd one, at 4 o'clock)
constexpr int RING[10] = {8, 7, 6, 5, 4, 3, 2, 1, 9, 0};

// The ring as a bar for a volume, filling clockwise: whole LEDs full, the last one dimmed by what is left over
void volume_bar(uint8_t volume, uint8_t* b) {
    double lit = volume / 10.0;
    for (int i = 0; i < 10; i++) {
        double part = lit - i;
        b[3 + RING[i]] = part >= 1 ? 0xff : part > 0 ? static_cast<uint8_t>(0x20 + part * 0xdf) : 0;
    }
    if (volume == 0) b[3 + RING[0]] = 0x10;    // a glimmer at 7 o'clock: at zero, not off
}

uint8_t ramp(long t, long from, long to, int a, int b) {   // a -> b linearly over [from, to]
    if (t <= from) return static_cast<uint8_t>(a);
    if (t >= to) return static_cast<uint8_t>(b);
    return static_cast<uint8_t>(a + (b - a) * (t - from) / (to - from));
}

}  // namespace

void LinkHw::leds_play(Anim a) {
    anim_ = a;
    anim_start_ = std::chrono::steady_clock::now();
    leds_tick();
}

void LinkHw::leds_volume(uint8_t volume, bool now) {
    anim_volume_ = volume;
    if (!led_volume_) {   // no bar: dark instead, but not over a running flourish
        if (now || (anim_ != Anim::READY && anim_ != Anim::CONNECTED)) leds_off();
        return;
    }
    if (!now && (anim_ == Anim::READY || anim_ == Anim::CONNECTED)) return;   // "ready" ends on the volume anyway
    leds_play(Anim::VOLUME);
}
void LinkHw::leds_ready(uint8_t volume) { anim_volume_ = volume; leds_play(Anim::READY); }
void LinkHw::leds_connected() {
    if (anim_ == Anim::READY) connected_pending_ = true;
    else leds_play(Anim::CONNECTED);
}

void LinkHw::leds_tick() {
    if (anim_ == Anim::NONE) return;
    auto now = std::chrono::steady_clock::now();
    if (now - last_frame_ < std::chrono::milliseconds(30)) return;     // ~30 frames a second at most
    long t = std::chrono::duration_cast<std::chrono::milliseconds>(now - anim_start_).count();
    uint8_t b[13] = {};
    switch (anim_) {
        case Anim::VOLUME:
            if (t >= 2000) { leds_off(); return; }
            volume_bar(anim_volume_, b);
            break;
        case Anim::READY:
            // 0.5 s: the ring fills round, the button rising (teal); 0.2 s all bright; 0.6 s fading; then the volume
            if (t < 500) {
                for (int i = 0; i < 10; i++) b[3 + RING[i]] = ramp(t, i * 50, i * 50 + 50, 0, 0xff);   // round, clockwise
                b[0] = b[2] = ramp(t, 0, 500, 0, 0x60);
            } else if (t < 700) {
                for (int i = 0; i < 10; i++) b[3 + i] = 0xff;
                b[0] = b[2] = 0x60;
                b[1] = 0x30;
            } else if (t < 1300) {
                for (int i = 0; i < 10; i++) b[3 + i] = ramp(t, 700, 1300, 0xff, 0);
                b[0] = b[2] = ramp(t, 700, 1300, 0x60, 0);
            } else {
                if (connected_pending_) { connected_pending_ = false; leds_play(Anim::CONNECTED); }
                else leds_volume(anim_volume_);
                return;
            }
            break;
        case Anim::CONNECTED: {
            // two quick pulses of the whole ring and the button
            bool on = (t < 120) || (t >= 260 && t < 380);
            if (t >= 600) { leds_volume(anim_volume_); return; }   // then the volume, as after "ready"
            if (on) {
                for (int i = 0; i < 10; i++) b[3 + i] = 0x50;
                b[0] = b[2] = 0x40;
            }
            break;
        }
        case Anim::HOLD: {
            // let go before the reset: back to dark; else the ring fills from 3 s to the reset, the button blinks amber
            if (held_ms() < 3000) { leds_off(); return; }
            int span = hold_full_ms_ - 3000 > 0 ? hold_full_ms_ - 3000 : 1;
            int lit = (hold_ms_ - 3000) * 10 / span;
            for (int i = 0; i < 10 && i <= lit; i++) b[3 + RING[i]] = 0x60;
            if ((t / 250) % 2 == 0) { b[1] = 0xff; b[2] = 0x40; }
            break;
        }
        case Anim::SETUP: {
            // the resting state while the Link offers its setup over Bluetooth; a slower frame rate will do
            if (now - last_frame_ < std::chrono::milliseconds(60)) return;
            if (setup_ == 2) {
                long ph = t % 1000;                                   // the button pulses once a second
                b[0] = static_cast<uint8_t>(ph < 500 ? ph * 0xc0 / 500 : (1000 - ph) * 0xc0 / 500);
                int head = static_cast<int>((t / 120) % 10);          // a light runs round, clockwise, with a tail
                b[3 + RING[head]] = 0x60;
                b[3 + RING[(head + 9) % 10]] = 0x20;
            } else {
                long ph = t % 3000;                                   // the button breathes, slowly
                b[0] = static_cast<uint8_t>(ph < 1500 ? ph * 0x50 / 1500 : (3000 - ph) * 0x50 / 1500);
            }
            break;
        }
        case Anim::IDENTIFY: {
            // 3 s: a bright light spins round the ring, the button white
            if (t >= 3000) { leds_off(); return; }
            int head = static_cast<int>((t / 50) % 10);
            for (int k = 0; k < 4; k++) b[3 + RING[(head + 10 - k) % 10]] = static_cast<uint8_t>(0xff >> (k * 2));
            b[0] = b[1] = b[2] = 0x80;
            break;
        }
        case Anim::AUTHORIZED: {
            // two green flashes of the button
            if (t >= 700) { leds_off(); return; }
            if ((t / 175) % 2 == 0) b[2] = 0xff;
            break;
        }
        case Anim::RESET: {
            // three green flashes of the button and the ring, then dark
            if (t >= 900) { leds_off(); return; }
            if ((t / 150) % 2 == 0) {
                b[2] = 0xff;
                for (int i = 0; i < 10; i++) b[3 + i] = 0x40;
            }
            break;
        }
        default:
            return;
    }
    last_frame_ = now;
    if (last_valid_ && std::memcmp(b, last_, sizeof b) == 0) return;
    std::memcpy(last_, b, sizeof b);
    last_valid_ = true;
    leds_write(b, 13);
}

void LinkHw::leds_off() {
    if (setup_) {                       // the setup's resting state instead of dark
        if (anim_ != Anim::SETUP) leds_play(Anim::SETUP);
        return;
    }
    anim_ = Anim::NONE;
    std::memset(last_, 0, sizeof last_);
    last_valid_ = true;
    leds_write(nullptr, 0);
}

int LinkHw::held_ms() const {
    int64_t at = down_at_ms_.load();
    return at ? static_cast<int>(steady_ms() - at) : 0;
}

bool LinkHw::take_long_hold(int ms) {
    if (held_ms() < ms || long_taken_.load()) return false;
    long_taken_.store(true);
    return true;
}

void LinkHw::leds_hold(int held_ms, int full_ms) {
    hold_ms_ = held_ms;
    hold_full_ms_ = full_ms > 0 ? full_ms : 1;
    if (anim_ != Anim::HOLD) leds_play(Anim::HOLD);
}

void LinkHw::leds_reset_done() { leds_play(Anim::RESET); }

void LinkHw::leds_setup(int mode) {
    if (mode == setup_) return;
    setup_ = mode;
    if (anim_ == Anim::NONE || anim_ == Anim::SETUP) {
        if (mode) leds_play(Anim::SETUP);
        else { anim_ = Anim::SETUP; leds_off(); }
    }
}
void LinkHw::leds_identify() { leds_play(Anim::IDENTIFY); }
void LinkHw::leds_authorized() { leds_play(Anim::AUTHORIZED); }

bool LinkHw::start_controls() {
    knob_fd_ = open_input("volumectrl@0");
    keys_fd_ = open_input("gpio-keys");
    opt_fd_ = open_input("optical-input");
    coax_fd_ = open_input("coaxial-input");
    hp_fd_ = open_input("headphone-jack");
    if (knob_fd_ < 0 && keys_fd_ < 0) return false;
    run_.store(true);
    controls_ = std::thread([this] { controls_run(); });
    return true;
}

void LinkHw::controls_run() {
    pollfd fds[2] = {{knob_fd_, POLLIN, 0}, {keys_fd_, POLLIN, 0}};
    while (run_.load()) {
        if (poll(fds, 2, 250) <= 0) continue;
        for (int k = 0; k < 2; k++) {
            if (fds[k].fd < 0 || !(fds[k].revents & POLLIN)) continue;
            input_event ev[16];
            ssize_t n = ::read(fds[k].fd, ev, sizeof ev);
            for (ssize_t i = 0; n > 0 && i < n / static_cast<ssize_t>(sizeof ev[0]); i++) {
                const input_event& e = ev[i];
                if (e.type == EV_SYN) continue;
                if (verbose_) std::fprintf(stderr, "controls: %s type %u code %u value %d\n",
                                           k ? "button" : "knob", e.type, e.code, e.value);
                // REL_X, one event per step of a smooth knob (no detents); the driver's +1 is counter-clockwise, and
                // clockwise is volume up (2026-12-09)
                if (k == 0 && e.type == EV_REL && (e.code == REL_X || e.code == REL_Y)) knob_ -= e.value;
                // the button: a press counts at release, if short; a hold goes to take_long_hold (the recovery)
                if (k == 1 && e.type == EV_KEY && e.value == 1) {
                    long_taken_.store(false);
                    down_at_ms_.store(steady_ms());
                } else if (k == 1 && e.type == EV_KEY && e.value == 0) {
                    int64_t at = down_at_ms_.exchange(0);
                    if (at && !long_taken_.load() && steady_ms() - at < 2000) presses_++;
                }
            }
        }
    }
}
