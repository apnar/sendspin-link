// sendspin-link: AVDTP, the stream setup of Bluetooth audio (A2DP), as a sink with one stream endpoint: SBC
// (sbc_decoder.h) at 44.1 or 48 kHz, any channel mode, and delay reporting (the phone delays its video by what the Link
// holds back).  The phone drives it on L2CAP PSM 25: it discovers the endpoint, reads its capabilities, sets a
// configuration, opens the stream (a second L2CAP channel on the same PSM: the media), starts and suspends it.
//
// From the AVDTP specification (v1.3), the signals a source sends a sink.  Pure: a signalling message in, the
// reply out, what changed as an event (tests/bt_proto_test.cpp, fuzz/fuzz_bt.cpp).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

class AvdtpSink {
public:
    enum class State { IDLE, CONFIGURED, OPEN, STREAMING };
    enum class Event { NONE, CONFIGURED, OPENED, STARTED, SUSPENDED, CLOSED };

    static constexpr uint8_t SEID = 1;
    static constexpr uint8_t MAX_BITPOOL = 53;   // A2DP's high quality for joint stereo at 44.1 and 48 kHz

    // One signalling message from the phone (a command, or the answer to one of ours); the reply to send ("" for none)
    std::string handle(const uint8_t* p, size_t n, Event* ev);

    // A DELAY_REPORT command for the phone (the delay in 1/10 ms): "" unless configured with delay reporting
    std::string delay_report(uint16_t tenths_ms);

    // The media channel closed under us, or the signalling channel went: back to the start
    void reset();

    State state() const { return state_; }
    uint32_t rate() const;                       // the configured sampling frequency (0: none)
    const uint8_t* sbc() const { return sbc_; }  // the configured SBC parameters (A2DP 4.3.2)
    bool delay_reporting() const { return delay_reporting_; }
    std::string describe() const;                // "SBC 44.1 kHz joint stereo, bitpool 2-53"

    // The SBC frames in one media packet (RTP, then A2DP's SBC payload header): their bytes, or false for a packet
    // that is not one (or a fragment of a frame, which phones do not send at the Link's MTU)
    static bool media_payload(const uint8_t* p, size_t n, const uint8_t** frames, size_t* len, uint16_t* seq);

private:
    std::string set_configuration(const uint8_t* caps, size_t n, uint8_t* bad_category, uint8_t* err);

    State state_ = State::IDLE;
    uint8_t sbc_[4] = {};
    uint8_t remote_seid_ = 0;                   // the phone's endpoint (INT SEID of the configuration)
    bool delay_reporting_ = false;
    uint8_t label_ = 0;                         // ours, for commands we send
};
