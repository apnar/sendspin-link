// AVDTP sink: see avdtp.h.  Section numbers are the AVDTP specification's (v1.3); the SBC fields are A2DP's (4.3.2)
#include "avdtp.h"

#include <cstdio>

namespace {

// 8.5: signal identifiers
enum : uint8_t {
    DISCOVER = 0x01, GET_CAPABILITIES = 0x02, SET_CONFIGURATION = 0x03, GET_CONFIGURATION = 0x04,
    RECONFIGURE = 0x05, OPEN = 0x06, START = 0x07, CLOSE = 0x08, SUSPEND = 0x09, ABORT = 0x0a,
    SECURITY_CONTROL = 0x0b, GET_ALL_CAPABILITIES = 0x0c, DELAY_REPORT = 0x0d,
};
// 8.4.2: message types; 8.4.1: packet types
enum : uint8_t { CMD = 0, GENERAL_REJECT = 1, ACCEPT = 2, REJECT = 3 };
// 8.21: service categories
enum : uint8_t { MEDIA_TRANSPORT = 1, REPORTING = 2, RECOVERY = 3, CONTENT_PROTECTION = 4, MEDIA_CODEC = 7,
                 DELAY_REPORTING = 8 };
// 8.20.6: error codes; A2DP 5.1.3: the codec's
enum : uint8_t {
    BAD_HEADER_FORMAT = 0x01, BAD_LENGTH = 0x11, BAD_ACP_SEID = 0x12, SEP_IN_USE = 0x13, SEP_NOT_IN_USE = 0x14,
    BAD_SERV_CATEGORY = 0x17, BAD_PAYLOAD_FORMAT = 0x18, NOT_SUPPORTED_COMMAND = 0x19, INVALID_CAPABILITIES = 0x1a,
    BAD_STATE = 0x31,
    INVALID_CODEC_TYPE = 0xc1, NOT_SUPPORTED_CODEC_TYPE = 0xc2, INVALID_SAMPLING_FREQUENCY = 0xc3,
    NOT_SUPPORTED_SAMPLING_FREQUENCY = 0xc4,
    INVALID_CHANNEL_MODE = 0xc5, INVALID_SUBBANDS = 0xc7, INVALID_ALLOCATION_METHOD = 0xc9,
    INVALID_MINIMUM_BITPOOL = 0xca, INVALID_MAXIMUM_BITPOOL = 0xcb, INVALID_BLOCK_LENGTH = 0xdd,
};

// What the Link takes: SBC at 44.1 and 48 kHz (the rates a sink must take; the output is not tried at 16 or 32), every
// channel mode, block length, subband count and allocation
constexpr uint8_t SBC_CAPS[4] = {0x3f, 0xff, 2, AvdtpSink::MAX_BITPOOL};

bool one_bit(uint8_t v) { return v && !(v & (v - 1)); }

std::string header(uint8_t label, uint8_t type, uint8_t signal) {
    return {static_cast<char>(label << 4 | type), static_cast<char>(signal & 0x3f)};
}

std::string codec_caps(const uint8_t sbc[4]) {
    // media type audio (0), codec SBC (0), then the four SBC bytes
    return {static_cast<char>(MEDIA_CODEC), 6, 0, 0, static_cast<char>(sbc[0]), static_cast<char>(sbc[1]),
            static_cast<char>(sbc[2]), static_cast<char>(sbc[3])};
}

}  // namespace

void AvdtpSink::reset() {
    state_ = State::IDLE;
    remote_seid_ = 0;
    delay_reporting_ = false;
}

uint32_t AvdtpSink::rate() const {
    if (state_ == State::IDLE) return 0;
    switch (sbc_[0] & 0xf0) {
        case 0x80: return 16000;
        case 0x40: return 32000;
        case 0x20: return 44100;
        case 0x10: return 48000;
        default: return 0;
    }
}

std::string AvdtpSink::describe() const {
    if (state_ == State::IDLE) return "";
    const char* mode = (sbc_[0] & 8) ? "mono" : (sbc_[0] & 4) ? "dual channel" : (sbc_[0] & 2) ? "stereo" : "joint stereo";
    char b[96];
    std::snprintf(b, sizeof b, "SBC %.1f kHz %s, bitpool %u-%u", rate() / 1000.0, mode, sbc_[2], sbc_[3]);
    return b;
}

// The configuration's service capabilities (8.21): SBC within what the Link takes, the transport, delay reporting
std::string AvdtpSink::set_configuration(const uint8_t* c, size_t n, uint8_t* bad_category, uint8_t* err) {
    bool codec = false, delay = false;
    uint8_t sbc[4] = {};
    while (n) {
        if (n < 2 || c[1] > n - 2) { *bad_category = 0; *err = BAD_LENGTH; return "bad"; }
        const uint8_t cat = c[0], len = c[1];
        const uint8_t* v = c + 2;
        if (cat == MEDIA_TRANSPORT) {
            if (len != 0) { *bad_category = cat; *err = BAD_PAYLOAD_FORMAT; return "bad"; }
        } else if (cat == DELAY_REPORTING) {
            if (len != 0) { *bad_category = cat; *err = BAD_PAYLOAD_FORMAT; return "bad"; }
            delay = true;
        } else if (cat == MEDIA_CODEC) {
            if (len < 2 || (v[0] >> 4) != 0) { *bad_category = cat; *err = INVALID_CODEC_TYPE; return "bad"; }
            if (v[1] != 0) { *bad_category = cat; *err = NOT_SUPPORTED_CODEC_TYPE; return "bad"; }
            if (len != 6) { *bad_category = cat; *err = BAD_PAYLOAD_FORMAT; return "bad"; }
            for (int i = 0; i < 4; i++) sbc[i] = v[2 + i];
            *bad_category = cat;
            if (!one_bit(sbc[0] & 0xf0)) { *err = INVALID_SAMPLING_FREQUENCY; return "bad"; }
            if (!(sbc[0] & SBC_CAPS[0] & 0xf0)) { *err = NOT_SUPPORTED_SAMPLING_FREQUENCY; return "bad"; }
            if (!one_bit(sbc[0] & 0x0f)) { *err = INVALID_CHANNEL_MODE; return "bad"; }
            if (!one_bit(sbc[1] & 0xf0)) { *err = INVALID_BLOCK_LENGTH; return "bad"; }
            if (!one_bit(sbc[1] & 0x0c)) { *err = INVALID_SUBBANDS; return "bad"; }
            if (!one_bit(sbc[1] & 0x03)) { *err = INVALID_ALLOCATION_METHOD; return "bad"; }
            if (sbc[2] < SBC_CAPS[2] || sbc[2] > sbc[3]) { *err = INVALID_MINIMUM_BITPOOL; return "bad"; }
            if (sbc[3] > SBC_CAPS[3]) { *err = INVALID_MAXIMUM_BITPOOL; return "bad"; }
            codec = true;
        } else {
            // (content protection, recovery, reporting, ...: not offered, so not to be configured)
            *bad_category = cat;
            *err = BAD_SERV_CATEGORY;
            return "bad";
        }
        c += 2 + len;
        n -= 2 + len;
    }
    if (!codec) { *bad_category = MEDIA_CODEC; *err = INVALID_CAPABILITIES; return "bad"; }
    for (int i = 0; i < 4; i++) sbc_[i] = sbc[i];
    delay_reporting_ = delay;
    return "";
}

std::string AvdtpSink::handle(const uint8_t* p, size_t n, Event* ev) {
    *ev = Event::NONE;
    if (n < 2) return "";
    const uint8_t label = p[0] >> 4, ptype = (p[0] >> 2) & 3, mtype = p[0] & 3, sig = p[1] & 0x3f;
    if (mtype != CMD) return "";             // the phone's answer to our delay report: nothing to do
    if (ptype != 0) return "";             // (fragmented commands: none that we take; their byte 1 is no signal)
    const uint8_t* q = p + 2;
    const size_t left = n - 2;
    auto reject = [&](uint8_t err) { return header(label, REJECT, sig) + std::string(1, static_cast<char>(err)); };
    auto accept = [&] { return header(label, ACCEPT, sig); };
    // the endpoint's SEID in the first byte's top six bits, for every command that names one
    auto ours = [&] { return left >= 1 && (q[0] >> 2) == SEID; };

    switch (sig) {
        case DISCOVER:
            // SEID, in use; media type audio, a sink
            return accept() + std::string{static_cast<char>(SEID << 2 | (state_ != State::IDLE ? 2 : 0)), 0x08};
        case GET_CAPABILITIES:
        case GET_ALL_CAPABILITIES: {
            if (left < 1) return reject(BAD_LENGTH);
            if (!ours()) return reject(BAD_ACP_SEID);
            std::string caps = std::string{static_cast<char>(MEDIA_TRANSPORT), 0} + codec_caps(SBC_CAPS);
            if (sig == GET_ALL_CAPABILITIES) caps += std::string{static_cast<char>(DELAY_REPORTING), 0};
            return accept() + caps;
        }
        case SET_CONFIGURATION: {
            // ACP SEID, INT SEID, then the capabilities; a rejection names the category and the error (8.9.3)
            auto rej = [&](uint8_t cat, uint8_t err) {
                return header(label, REJECT, sig) + std::string{static_cast<char>(cat), static_cast<char>(err)};
            };
            if (left < 2) return rej(0, BAD_LENGTH);
            if (!ours()) return rej(0, BAD_ACP_SEID);
            if (state_ != State::IDLE) return rej(0, SEP_IN_USE);
            uint8_t cat = 0, err = 0;
            if (!set_configuration(q + 2, left - 2, &cat, &err).empty()) return rej(cat, err);
            remote_seid_ = q[1] >> 2;
            state_ = State::CONFIGURED;
            *ev = Event::CONFIGURED;
            return accept();
        }
        case GET_CONFIGURATION:
            if (!ours()) return reject(BAD_ACP_SEID);
            if (state_ == State::IDLE) return reject(BAD_STATE);
            return accept() + std::string{static_cast<char>(MEDIA_TRANSPORT), 0} + codec_caps(sbc_) +
                   (delay_reporting_ ? std::string{static_cast<char>(DELAY_REPORTING), 0} : std::string());
        case RECONFIGURE: {
            // only the codec may change, only while open and not streaming (8.11)
            auto rej = [&](uint8_t cat, uint8_t err) {
                return header(label, REJECT, sig) + std::string{static_cast<char>(cat), static_cast<char>(err)};
            };
            if (!ours()) return rej(0, BAD_ACP_SEID);
            if (state_ != State::OPEN) return rej(0, SEP_NOT_IN_USE);
            // the codec only (content protection is not offered): any other element is invalid here
            for (size_t at = 1; at + 2 <= left;) {
                if (q[at] != MEDIA_CODEC) return rej(q[at], INVALID_CAPABILITIES);
                at += 2 + q[at + 1];
            }
            const bool keep_delay = delay_reporting_;
            uint8_t cat = 0, err = 0;
            if (!set_configuration(q + 1, left - 1, &cat, &err).empty()) return rej(cat, err);
            delay_reporting_ = keep_delay;
            *ev = Event::CONFIGURED;
            return accept();
        }
        case OPEN:
            if (!ours()) return reject(BAD_ACP_SEID);
            if (state_ != State::CONFIGURED) return reject(BAD_STATE);
            state_ = State::OPEN;
            *ev = Event::OPENED;
            return accept();
        case START:
        case SUSPEND: {
            // a list of SEIDs; a rejection names the first bad one and the error (8.13.3)
            if (!ours()) return header(label, REJECT, sig) + std::string{static_cast<char>(left ? q[0] : 0),
                                                                          static_cast<char>(BAD_ACP_SEID)};
            const State need = sig == START ? State::OPEN : State::STREAMING;
            if (state_ != need)
                return header(label, REJECT, sig) + std::string{static_cast<char>(q[0]), static_cast<char>(BAD_STATE)};
            state_ = sig == START ? State::STREAMING : State::OPEN;
            *ev = sig == START ? Event::STARTED : Event::SUSPENDED;
            return accept();
        }
        case CLOSE:
            if (!ours()) return reject(BAD_ACP_SEID);
            if (state_ != State::OPEN && state_ != State::STREAMING) return reject(BAD_STATE);
            reset();
            *ev = Event::CLOSED;
            return accept();
        case ABORT:
            // accepted, never rejected; for another endpoint, no answer at all (8.16)
            if (!ours()) return "";
            if (state_ != State::IDLE) *ev = Event::CLOSED;
            reset();
            return accept();
        case DELAY_REPORT:
            return reject(NOT_SUPPORTED_COMMAND);   // (a source reports no delay to a sink)
        case SECURITY_CONTROL:
            if (!ours()) return reject(BAD_ACP_SEID);
            return reject(NOT_SUPPORTED_COMMAND);
        default:
            return header(label, GENERAL_REJECT, sig);
    }
}

std::string AvdtpSink::delay_report(uint16_t tenths_ms) {
    if (state_ == State::IDLE || !delay_reporting_ || !remote_seid_) return "";
    label_ = static_cast<uint8_t>((label_ + 1) & 0x0f);
    return header(label_, CMD, DELAY_REPORT) +
           std::string{static_cast<char>(remote_seid_ << 2), static_cast<char>(tenths_ms >> 8),
                       static_cast<char>(tenths_ms & 0xff)};
}

bool AvdtpSink::media_payload(const uint8_t* p, size_t n, const uint8_t** frames, size_t* len, uint16_t* seq) {
    // RTP (RFC 3550): version 2, CSRCs after the 12 fixed bytes, an optional extension; then one byte: fragmented,
    // starting, last, reserved, number of frames (A2DP 4.3.4)
    if (n < 13 || (p[0] >> 6) != 2) return false;
    size_t at = 12 + 4 * static_cast<size_t>(p[0] & 0x0f);
    if (p[0] & 0x10) {
        if (n < at + 4) return false;
        at += 4 + 4 * static_cast<size_t>(p[at + 2] << 8 | p[at + 3]);
    }
    if (at >= n) return false;   // (CSRCs or an extension longer than the packet)
    if (p[0] & 0x20) {           // padding: its count in the last byte, never into the header
        if (p[n - 1] == 0 || p[n - 1] > n - at - 1) return false;
        n -= p[n - 1];
    }
    if (n < at + 1 || (p[at] & 0x80)) return false;
    *seq = static_cast<uint16_t>(p[2] << 8 | p[3]);
    *frames = p + at + 1;
    *len = n - at - 1;
    return true;
}
