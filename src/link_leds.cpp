// sendspin-link: the Echo Link's LEDs (link_leds.h)
#include "link_leds.h"

#include <fcntl.h>
#include <unistd.h>

#include <cstdio>
#include <algorithm>
#include <cstring>

bool LinkLeds::write_rgb(const uint8_t* bytes, int n) {
    if (!rgb_on_) {
        int fd = ::open("/sys/class/leds/sub:rgb/brightness", O_WRONLY | O_CLOEXEC);
        if (fd < 0) return false;
        rgb_on_ = ::write(fd, "255", 3) == 3;
        ::close(fd);
    }
    uint8_t c[3];
    led_fold_rgb(bytes, n, pct_, c);
    int fd = ::open("/sys/class/leds/sub:rgb/multi_intensity", O_WRONLY | O_CLOEXEC);
    if (fd < 0) return false;
    char buf[16];
    const int len = std::snprintf(buf, sizeof buf, "%u %u %u", c[0], c[1], c[2]);   // the driver's red, green, blue
    const bool ok = ::write(fd, buf, static_cast<size_t>(len)) == len;
    ::close(fd);
    return ok;
}

bool LinkLeds::write(const uint8_t* bytes, int n) {
    if (single_) return write_rgb(bytes, n);
    int fd = ::open("/sys/class/leds/aw9120_led/echoux", O_WRONLY | O_CLOEXEC);
    if (fd < 0) return false;
    char buf[8 + 2 * 13] = "solid ";
    size_t len = 6;
    for (int i = 0; i < n; i++) len += static_cast<size_t>(std::snprintf(buf + len, sizeof buf - len, "%02x", bytes[i]));
    if (n == 0) buf[len++] = '0';
    bool ok = ::write(fd, buf, len) == static_cast<ssize_t>(len);
    ::close(fd);
    return ok;
}

// The white LEDs are scaled by the AW9120's global brightness (0..255); the driver starts at 0 (the settings' default
// 40 % is the 100 Amazon's own software used)
void LinkLeds::set_brightness(int pct) {
    pct = pct < 0 ? 0 : pct > 100 ? 100 : pct;
    pct_ = pct;
    update_status();
    if (single_) {   // (the white is scaled in the colour written: the next frame has it)
        last_valid_ = false;
        return;
    }
    int fd = ::open("/sys/class/leds/aw9120_led/brightness", O_WRONLY | O_CLOEXEC);
    if (fd < 0) return;
    char b[8];
    int n = std::snprintf(b, sizeof b, "%d", (pct * 255 + 50) / 100);
    (void)!::write(fd, b, static_cast<size_t>(n));
    ::close(fd);
}

// The status light's green follows the brightness setting (the AW9120's global brightness scales only the white
// LEDs): about 0x19 of 255 at the default 40 %, a glow rather than a light; dark at 0 %
void LinkLeds::set_status_light(bool on) {
    status_on_ = on;
    update_status();
}

void LinkLeds::set_status_ok(bool ok) {
    status_ok_ = ok;
    update_status();
}

void LinkLeds::set_status_music(int32_t rgb) {
    if (rgb == music_rgb_) return;
    music_rgb_ = rgb;
    update_status();
}

// The level both kinds share: about 0x19 of 255 at the default 40 % brightness.  The music's colour is scaled so its
// strongest channel has that level (the hue kept, as dim as the green); a colour with nothing in it shows nothing
void LinkLeds::update_status() {
    const int level = pct_ > 0 ? std::max(4, 0x40 * pct_ / 100) : 0;
    uint8_t c[3] = {0, 0, 0};
    if (music_rgb_ >= 0 && level) {
        const int r = music_rgb_ >> 16 & 0xff, g = music_rgb_ >> 8 & 0xff, b = music_rgb_ & 0xff;
        const int top = std::max({r, g, b});
        if (top > 0) {
            c[0] = static_cast<uint8_t>(r * level / top);
            c[1] = static_cast<uint8_t>(g * level / top);
            c[2] = static_cast<uint8_t>(b * level / top);
        }
    } else if (status_on_ && status_ok_) {
        c[1] = static_cast<uint8_t>(level);
    }
    if (std::memcmp(c, in_.status, 3) == 0) return;
    std::memcpy(in_.status, c, 3);
    if (anim_ == LedAnim::NONE) off();          // idle: shown (or taken away) now; an animation ends on it
    else if (anim_ == LedAnim::VOLUME) last_valid_ = false;
}

void LinkLeds::play(LedAnim a) {
    anim_ = a;
    start_ = std::chrono::steady_clock::now();
    tick();
}

void LinkLeds::volume(uint8_t v, bool now) {
    in_.volume = v;
    const bool flourish = anim_ == LedAnim::READY || anim_ == LedAnim::CONNECTED;
    if (!show_volume_) {   // no bar: dark instead, but not over a running flourish
        if (now || !flourish) off();
        return;
    }
    if (!now && flourish) return;   // "ready" ends on the volume anyway
    play(LedAnim::VOLUME);
}

void LinkLeds::ready(uint8_t v) {
    in_.volume = v;
    play(LedAnim::READY);
}

void LinkLeds::connected() {
    if (anim_ == LedAnim::READY) in_.connected_pending = true;
    else play(LedAnim::CONNECTED);
}

void LinkLeds::hold(int held, int full_ms) {
    in_.hold_full_ms = full_ms > 0 ? full_ms : 1;
    in_.held_ms = held;
    if (anim_ != LedAnim::HOLD) play(LedAnim::HOLD);
}

void LinkLeds::reset_done() { play(LedAnim::RESET); }
void LinkLeds::identify() { play(LedAnim::IDENTIFY); }
void LinkLeds::authorized() { play(LedAnim::AUTHORIZED); }

// The resting states (led_frames.h REST): shown now when nothing else plays, or after what plays
void LinkLeds::rest_changed() {
    if (anim_ != LedAnim::NONE && anim_ != LedAnim::REST && anim_ != LedAnim::VISUAL) return;   // an animation ends on off()
    if (led_resting(in_)) {
        if (anim_ != LedAnim::REST) play(LedAnim::REST);
    } else {
        anim_ = LedAnim::NONE;
        off();
    }
}

void LinkLeds::setup(int mode) {
    if (mode == in_.setup) return;
    in_.setup = mode;
    rest_changed();
}

void LinkLeds::confirm(bool on) {
    if (on == in_.confirm) return;
    in_.confirm = on;
    rest_changed();
}

void LinkLeds::bt_pairing(bool on) {
    if (on == in_.bt_pairing) return;
    in_.bt_pairing = on;
    rest_changed();
}

void LinkLeds::muted(bool on) {
    if (on == in_.muted) return;
    in_.muted = on;
    rest_changed();
}

void LinkLeds::net_down(bool on) {
    if (on == in_.net_down) return;
    in_.net_down = on;
    rest_changed();
}

void LinkLeds::visual(bool beat_mode, uint16_t loudness, long since_beat_ms, bool downbeat) {
    if ((anim_ != LedAnim::NONE && anim_ != LedAnim::VISUAL) || led_resting(in_)) return;
    const auto now = std::chrono::steady_clock::now();
    if (anim_ == LedAnim::VISUAL && now - last_frame_ < std::chrono::milliseconds(30)) return;
    anim_ = LedAnim::VISUAL;
    last_frame_ = now;
    uint8_t b[13];
    led_visual(beat_mode, loudness, since_beat_ms, downbeat, in_.status, b);
    if (last_valid_ && std::memcmp(b, last_, sizeof b) == 0) return;
    std::memcpy(last_, b, sizeof b);
    last_valid_ = true;
    write(b, 13);
}

void LinkLeds::visual_off() {
    if (anim_ == LedAnim::VISUAL) off();
}

void LinkLeds::tick() {
    if (anim_ == LedAnim::NONE || anim_ == LedAnim::VISUAL) return;
    const auto now = std::chrono::steady_clock::now();
    // ~30 frames a second at most; the setup's slow resting state ~16
    const auto gap = std::chrono::milliseconds(anim_ == LedAnim::REST ? 60 : 30);
    if (now - last_frame_ < gap) return;
    const long t = std::chrono::duration_cast<std::chrono::milliseconds>(now - start_).count();
    if (anim_ == LedAnim::HOLD && held_ms) in_.held_ms = held_ms();
    uint8_t b[13];
    switch (led_frame(anim_, t, in_, b)) {
        case LedNext::DRAW: break;
        case LedNext::OFF: off(); return;
        case LedNext::VOLUME: volume(in_.volume); return;
        case LedNext::CONNECTED:
            in_.connected_pending = false;
            play(LedAnim::CONNECTED);
            return;
    }
    last_frame_ = now;
    if (last_valid_ && std::memcmp(b, last_, sizeof b) == 0) return;
    std::memcpy(last_, b, sizeof b);
    last_valid_ = true;
    write(b, 13);
}

void LinkLeds::off() {
    if (led_resting(in_)) {             // a resting state instead of dark
        if (anim_ != LedAnim::REST) play(LedAnim::REST);
        return;
    }
    anim_ = LedAnim::NONE;
    std::memset(last_, 0, sizeof last_);
    last_valid_ = true;
    if (in_.status[0] || in_.status[1] || in_.status[2]) {   // the status light: the button dim, the ring dark
        led_status(in_.status, last_);
        write(last_, 13);
        return;
    }
    write(nullptr, 0);
}
