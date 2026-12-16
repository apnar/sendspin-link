// sendspin-link: AVRCP on Bluetooth audio's control channel (L2CAP PSM 23, AVCTP), both ways:
//   - a target for the phone: absolute volume (the phone's volume is the Link's: it sets it, and is told when the
//     knob changes it), and the plain unit and subunit questions;
//   - a controller toward the phone: play, pause, next, previous from the action button (pass-through keys).
// Nothing else (no metadata, no browsing).  From the AVRCP specification (v1.5) and AV/C's panel subunit.  Pure:
// tests/bt_proto_test.cpp, fuzz/fuzz_bt.cpp.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

class Avrcp {
public:
    // Pass-through operation IDs (AV/C panel subunit)
    enum Key : uint8_t { VOLUME_UP = 0x41, VOLUME_DOWN = 0x42, PLAY = 0x44, STOP = 0x45, PAUSE = 0x46, NEXT = 0x4b,
                         PREVIOUS = 0x4c };

    // One AVCTP message from the phone; the reply ("" for none).  *volume: set (0..127) when the phone set its
    // absolute volume, else -1.  *step (if given): +1 or -1 when the phone pressed volume up or down (a source
    // without absolute volume sends those keys), else 0
    std::string handle(const uint8_t* p, size_t n, int* volume, int* step = nullptr);

    // The Link's volume (0..127) changed by something else than the phone: the CHANGED notification it registered
    // for ("" when it did not, or the volume is what it last heard)
    std::string volume_changed(uint8_t v);
    void set_volume(uint8_t v) { volume_ = v & 0x7f; }   // the volume, nothing sent (at the start of a connection)

    // A key's press or release: one command to send (each an L2CAP packet of its own; the press first)
    std::string key(Key k, bool released);

    void reset();                    // a new connection

private:
    std::string command(uint8_t ctype, uint8_t opcode, const std::string& operands);
    uint8_t volume_ = 0x40;
    bool registered_ = false;        // the phone waits for a volume change (its label below)
    uint8_t reg_label_ = 0;
    uint8_t label_ = 0;              // ours, for commands we send
};
