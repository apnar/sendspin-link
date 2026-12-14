// sendspin-link: what a press of the action button does (app.cpp acts on it; tests/led_frames_test.cpp checks it).
// One press: play/pause, or mute (the `button` setting); two in a row: next; three: previous.  Play/pause while
// muted unmutes first (and plays when the group is stopped).  A source with no pause (Music Assistant playing a live
// input, this Link's own line-in among them) is muted instead, and the next press unmutes it: Music Assistant lists
// pause among its commands for those too and then refuses it, so app.cpp also mutes when the group still plays
// 1.5 s after a pause (PAUSE_CHECK_MS)
#pragma once

#include <string>

enum class ButtonAction { NONE, PLAY, PAUSE, NEXT, PREVIOUS, MUTE, UNMUTE, UNMUTE_AND_PLAY, NOT_OFFERED };

struct ButtonState {
    bool muted = false;
    bool playing = false;           // the group (the server's state, else audio in the last 1.5 s)
    bool state_known = false;       // the server's controller state is there (its commands known)
    bool can_pause = false, can_next = false, can_previous = false;
};

inline ButtonAction button_action(int presses, const std::string& setting, const ButtonState& s) {
    if (setting == "none" || presses <= 0) return ButtonAction::NONE;
    if (presses >= 2) {
        bool next = presses == 2;
        if (!(next ? s.can_next : s.can_previous)) return ButtonAction::NOT_OFFERED;
        return next ? ButtonAction::NEXT : ButtonAction::PREVIOUS;
    }
    if (setting == "mute") return s.muted ? ButtonAction::UNMUTE : ButtonAction::MUTE;
    if (s.muted) return s.playing ? ButtonAction::UNMUTE : ButtonAction::UNMUTE_AND_PLAY;
    if (!s.playing) return ButtonAction::PLAY;
    // (no state from the server yet: a pause is worth a try)
    return s.can_pause || !s.state_known ? ButtonAction::PAUSE : ButtonAction::MUTE;
}
