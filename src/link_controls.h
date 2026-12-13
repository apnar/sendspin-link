// sendspin-link: the Echo Link's knob and action button, read by a thread of their own; the main loop takes what
// came.  Input devices "volumectrl@0" (the knob, a rotary encoder: smooth, no detents, REL_X -1/+1 per step, +1
// counter-clockwise; clockwise is up here) and "gpio-keys" (the action button, KEY_PLAYPAUSE)
#pragma once

#include <atomic>
#include <cstdint>
#include <thread>

#include "util/waker.h"

// An input device by its name (/dev/input/event*), opened non-blocking; -1 when there is none
int open_input_device(const char* name);

class LinkControls {
public:
    LinkControls() = default;
    ~LinkControls();
    LinkControls(const LinkControls&) = delete;
    LinkControls& operator=(const LinkControls&) = delete;

    bool start();                                          // false: neither device found
    int take_knob() { return knob_.exchange(0); }          // steps since the last call, + clockwise
    int take_presses() { return presses_.exchange(0); }   // short presses, counted at release (under 2 s)
    int held_ms() const;                                   // how long the button has been down now, 0 if up
    bool take_long_hold(int ms);                           // once per hold, when it reaches ms (no press at release)

private:
    void run();

    std::thread thread_;
    std::atomic<bool> run_{false};
    sl::Waker wake_;                       // the stop
    int knob_fd_ = -1, keys_fd_ = -1;
    std::atomic<int> knob_{0};
    std::atomic<int> presses_{0};
    std::atomic<int64_t> down_at_ms_{0};   // the button's press time (mono_ms), 0 while up
    std::atomic<bool> long_taken_{false};  // this hold reached the long-hold action: its release is no press
};
