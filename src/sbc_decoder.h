// sendspin-link: an SBC decoder (A2DP's mandatory codec, Bluetooth A2DP specification Appendix B), for the Bluetooth
// audio from a phone (bt_audio.h).  Our own, from the specification: floating point, any of SBC's modes (16, 32,
// 44.1 and 48 kHz; mono, dual channel, stereo, joint stereo; 4 or 8 subbands; 4 to 16 blocks; loudness or SNR
// allocation).  tests/sbc_test.cpp checks it against BlueZ's sbcdec.
//
// Not thread safe: one decoder per stream (it holds the synthesis filter's history).
#pragma once

#include <cstddef>
#include <cstdint>

class SbcDecoder {
public:
    static constexpr int MAX_FRAMES = 16 * 8;   // samples per channel in one SBC frame (blocks x subbands)

    struct Frame {
        uint32_t rate = 0;
        int channels = 0;          // 1 or 2 in the stream (the output is always stereo)
        int frames = 0;            // samples per channel decoded (blocks x subbands)
        size_t length = 0;         // the SBC frame's bytes
    };

    // The SBC frame at p (n bytes there): decoded into out (stereo, interleaved, MAX_FRAMES x 2 room; mono is
    // copied to both sides).  Returns the frame's length in bytes (> 0) when it was decoded; 0 when p does not hold a
    // whole frame (no sync word, a reserved value, or fewer than its length); -1 when its CRC is wrong (f->length
    // still says how much to skip, and out is silence).
    long decode(const uint8_t* p, size_t n, int16_t* out, Frame* f);

    // The length of the SBC frame whose header is at p (at least 4 bytes), 0 if it is not one
    static size_t frame_length(const uint8_t* p, size_t n);

    void reset();                  // a new stream: the filter's history cleared

private:
    float v_[2][160] = {};         // the synthesis filter's V, per channel (20 x subbands)
};
