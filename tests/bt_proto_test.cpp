// Bluetooth audio's protocols, pure (src/bt_sdp.cpp, src/avdtp.cpp, src/avrcp.cpp): what a phone sends, byte for
// byte as the specifications lay it out, and what the Link must answer.  Plus the drift resampler
// (src/drift_resampler.h): a ratio of 1 passes the samples through, another changes the pitch by just that much
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "avdtp.h"
#include "avrcp.h"
#include "bt_sdp.h"
#include "drift_resampler.h"

static int fails = 0;
static void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) ++fails;
}

using B = std::vector<uint8_t>;
static std::string str(const B& b) { return {b.begin(), b.end()}; }
static B bytes(const std::string& s) { return {s.begin(), s.end()}; }
static bool has(const std::string& hay, const B& needle) { return hay.find(str(needle)) != std::string::npos; }

static std::string sdp_req(const sdp::Server& s, const B& pdu, uint16_t mtu = 672) {
    return s.handle(pdu.data(), pdu.size(), mtu);
}

static void test_sdp() {
    const sdp::Server s(sdp::audio_records());
    // ServiceSearchAttributeRequest: pattern {Audio Sink}, max 0xffff, every attribute (range 0x0000-0xffff), no
    // continuation
    B req = {0x06, 0x00, 0x01, 0x00, 0x0f, 0x35, 0x03, 0x19, 0x11, 0x0b, 0xff, 0xff,
             0x35, 0x05, 0x0a, 0x00, 0x00, 0xff, 0xff, 0x00};
    std::string r = sdp_req(s, req);
    check(r.size() > 10 && static_cast<uint8_t>(r[0]) == 0x07 && r[1] == 0 && r[2] == 1, "SDP: search-attribute answered");
    check(has(r, {0x19, 0x11, 0x0b}) && has(r, {0x09, 0x00, 0x19}) && has(r, {0x19, 0x11, 0x0d, 0x09, 0x01, 0x03}),
          "SDP: the A2DP sink's record (Audio Sink, PSM 25, A2DP 1.3)");
    check(!has(r, {0x19, 0x11, 0x0c}), "SDP: only the matching record");
    check(r.back() == 0, "SDP: no continuation when it fits");

    // by L2CAP: all three records
    B req_l2 = req;
    req_l2[8] = 0x01;
    req_l2[9] = 0x00;
    r = sdp_req(s, req_l2);
    check(has(r, {0x19, 0x11, 0x0b}) && has(r, {0x19, 0x11, 0x0c}) && has(r, {0x19, 0x11, 0x0e, 0x19, 0x11, 0x0f}),
          "SDP: L2CAP matches every record (sink, AVRCP target, AVRCP controller)");
    check(has(r, {0x09, 0x03, 0x11, 0x09, 0x00, 0x02}), "SDP: the AVRCP target is category 2 (absolute volume)");

    // continuation: at most 30 bytes a time, followed to the end, gives the same whole
    std::string whole;
    {
        const std::string all = sdp_req(s, req_l2);
        const size_t cnt = static_cast<size_t>(static_cast<uint8_t>(all[5]) << 8 | static_cast<uint8_t>(all[6]));
        whole = all.substr(7, cnt);
    }
    std::string got;
    B cont = {0x00};
    int rounds = 0;
    for (; rounds < 100; rounds++) {
        B q = {0x06, 0x00, static_cast<uint8_t>(rounds), 0x00, 0x00, 0x35, 0x03, 0x19, 0x01, 0x00, 0x00, 30,
               0x35, 0x05, 0x0a, 0x00, 0x00, 0xff, 0xff};
        q.insert(q.end(), cont.begin(), cont.end());
        q[4] = static_cast<uint8_t>(q.size() - 5);
        const std::string a = sdp_req(s, q);
        if (a.size() < 8 || static_cast<uint8_t>(a[0]) != 0x07) break;
        const size_t cnt = static_cast<size_t>(static_cast<uint8_t>(a[5]) << 8 | static_cast<uint8_t>(a[6]));
        check(cnt <= 30 || rounds, "");
        got += a.substr(7, cnt);
        cont = bytes(a.substr(7 + cnt));
        if (cont.size() == 1 && cont[0] == 0) break;
    }
    check(rounds > 3 && got == whole, "SDP: an answer in pieces (continuation) adds up to the whole");

    // ServiceSearchRequest {AVRCP target}: one handle
    B ss = {0x02, 0x00, 0x09, 0x00, 0x08, 0x35, 0x03, 0x19, 0x11, 0x0c, 0x00, 0x10, 0x00};
    r = sdp_req(s, ss);
    check(r.size() == 5 + 4 + 4 + 1 && static_cast<uint8_t>(r[0]) == 0x03 && r[6] == 1 &&
              has(r, {0x00, 0x01, 0x00, 0x02}),
          "SDP: search finds the AVRCP target's handle");
    // ServiceAttributeRequest for the sink's profile list
    B sa = {0x04, 0x00, 0x0a, 0x00, 0x0c, 0x00, 0x01, 0x00, 0x01, 0x00, 0x40, 0x35, 0x03, 0x09, 0x00, 0x09, 0x00};
    r = sdp_req(s, sa);
    check(static_cast<uint8_t>(r[0]) == 0x05 && has(r, {0x19, 0x11, 0x0d, 0x09, 0x01, 0x03}),
          "SDP: one attribute of one record");
    sa[8] = 0x09;   // a handle that is not there
    r = sdp_req(s, sa);
    check(r.size() == 7 && r[0] == 0x01 && r[6] == 0x02, "SDP: an unknown handle: error 2");
    // malformed: a length that lies, a bad continuation, a pattern that is not a sequence
    B bad = req;
    bad[4] = 0x20;
    r = sdp_req(s, bad);
    check(r[0] == 0x01 && r[6] == 0x04, "SDP: a wrong parameter length: error 4");
    bad = req;
    bad.back() = 0x02;
    bad.push_back(0xff);
    bad.push_back(0xff);
    bad[4] = static_cast<uint8_t>(bad.size() - 5);
    r = sdp_req(s, bad);
    check(r[0] == 0x01 && r[6] == 0x05, "SDP: a continuation state beyond the answer: error 5");
    bad = req;
    bad[5] = 0x19;
    r = sdp_req(s, bad);
    check(r[0] == 0x01 && r[6] == 0x03, "SDP: a pattern that is not a sequence: error 3");
}

static std::string av(AvdtpSink& a, const B& m, AvdtpSink::Event* ev) { return a.handle(m.data(), m.size(), ev); }

static void test_avdtp() {
    AvdtpSink a;
    AvdtpSink::Event ev;
    std::string r = av(a, {0x10, 0x01}, &ev);   // DISCOVER, label 1
    check(r == str({0x12, 0x01, 0x04, 0x08}), "AVDTP: discover: SEID 1, free, an audio sink");
    r = av(a, {0x20, 0x02, 0x04}, &ev);         // GET_CAPABILITIES of SEID 1
    check(r == str({0x22, 0x02, 0x01, 0x00, 0x07, 0x06, 0x00, 0x00, 0x3f, 0xff, 0x02, 53}),
          "AVDTP: capabilities: the transport, SBC (every mode), bitpool 2-53");
    r = av(a, {0x30, 0x0c, 0x04}, &ev);         // GET_ALL_CAPABILITIES
    check(r.size() == 14 && r[12] == 0x08 && r[13] == 0, "AVDTP: all capabilities add delay reporting");
    r = av(a, {0x30, 0x02, 0x08}, &ev);         // SEID 2: none
    check(r == str({0x33, 0x02, 0x12}), "AVDTP: an unknown SEID: BAD_ACP_SEID");
    // SET_CONFIGURATION: ACP 1, INT 3; transport; SBC 44.1 joint, 16 blocks, 8 subbands, loudness, 2-53; delay
    const B setconf = {0x40, 0x03, 0x04, 0x0c, 0x01, 0x00, 0x07, 0x06, 0x00, 0x00, 0x21, 0x15, 0x02, 53, 0x08, 0x00};
    r = av(a, setconf, &ev);
    check(r == str({0x42, 0x03}) && ev == AvdtpSink::Event::CONFIGURED && a.rate() == 44100 && a.delay_reporting(),
          "AVDTP: a configuration taken (44.1 kHz, delay reporting)");
    check(a.describe() == "SBC 44.1 kHz joint stereo, bitpool 2-53", "AVDTP: described as " + a.describe());
    r = a.delay_report(1700);
    check(r.size() == 5 && (static_cast<uint8_t>(r[0]) & 0x0f) == 0x00 && r[1] == 0x0d && r[2] == 0x0c &&
              static_cast<uint8_t>(r[3]) == 0x06 && static_cast<uint8_t>(r[4]) == 0xa4,
          "AVDTP: a delay report to the phone's SEID (170.0 ms)");
    r = av(a, setconf, &ev);
    check(r == str({0x43, 0x03, 0x00, 0x13}), "AVDTP: configured again: SEP_IN_USE");
    r = av(a, {0x50, 0x04, 0x04}, &ev);
    check(r.size() == 14 && r[0] == 0x52, "AVDTP: get configuration");
    r = av(a, {0x60, 0x07, 0x04}, &ev);         // START before OPEN
    check(r == str({0x63, 0x07, 0x04, 0x31}), "AVDTP: start before open: BAD_STATE");
    r = av(a, {0x70, 0x06, 0x04}, &ev);
    check(r == str({0x72, 0x06}) && ev == AvdtpSink::Event::OPENED, "AVDTP: open");
    r = av(a, {0x80, 0x07, 0x04}, &ev);
    check(r == str({0x82, 0x07}) && ev == AvdtpSink::Event::STARTED && a.state() == AvdtpSink::State::STREAMING,
          "AVDTP: start");
    r = av(a, {0x90, 0x09, 0x04}, &ev);
    check(r == str({0x92, 0x09}) && ev == AvdtpSink::Event::SUSPENDED, "AVDTP: suspend");
    // RECONFIGURE (open, not streaming): 48 kHz stereo
    r = av(a, {0xa0, 0x05, 0x04, 0x07, 0x06, 0x00, 0x00, 0x12, 0x15, 0x02, 40}, &ev);
    check(r == str({0xa2, 0x05}) && a.rate() == 48000 && a.delay_reporting(), "AVDTP: reconfigured to 48 kHz");
    r = av(a, {0xb0, 0x08, 0x04}, &ev);
    check(r == str({0xb2, 0x08}) && ev == AvdtpSink::Event::CLOSED && a.state() == AvdtpSink::State::IDLE, "AVDTP: close");
    // bad configurations
    B two = setconf;
    two[10] = 0x31;   // 44.1 and 48 kHz both
    r = av(a, two, &ev);
    check(r == str({0x43, 0x03, 0x07, 0xc3}) && a.state() == AvdtpSink::State::IDLE,
          "AVDTP: two sampling frequencies: INVALID_SAMPLING_FREQUENCY");
    B big = setconf;
    big[13] = 64;
    r = av(a, big, &ev);
    check(r == str({0x43, 0x03, 0x07, 0xcb}), "AVDTP: a bitpool above 53: INVALID_MAXIMUM_BITPOOL");
    B aac = setconf;
    aac[9] = 0x02;
    r = av(a, aac, &ev);
    check(r == str({0x43, 0x03, 0x07, 0xc2}), "AVDTP: AAC: NOT_SUPPORTED_CODEC_TYPE");
    B cp = {0x40, 0x03, 0x04, 0x0c, 0x04, 0x02, 0x02, 0x00};
    r = av(a, cp, &ev);
    check(r == str({0x43, 0x03, 0x04, 0x17}), "AVDTP: content protection: BAD_SERV_CATEGORY");
    r = av(a, {0xc0, 0x3f}, &ev);
    check(r == str({0xc1, 0x3f}), "AVDTP: an unknown signal: general reject");
    r = av(a, {0xd0, 0x0a, 0x04}, &ev);
    check(r == str({0xd2, 0x0a}), "AVDTP: abort, always accepted");
    r = av(a, {0xe2, 0x0d}, &ev);
    check(r.empty(), "AVDTP: the phone's accept of our command: no answer");
    // media: RTP (no CSRC), then the SBC payload header (2 frames)
    B rtp = {0x80, 0x60, 0x12, 0x34, 0, 0, 0, 0, 0, 0, 0, 1, 0x02, 0x9c, 0xaa};
    const uint8_t* fr;
    size_t len;
    uint16_t seq;
    check(AvdtpSink::media_payload(rtp.data(), rtp.size(), &fr, &len, &seq) && fr == rtp.data() + 13 && len == 2 &&
              seq == 0x1234,
          "AVDTP: a media packet's SBC frames");
    rtp[12] = 0x82;   // fragmented
    check(!AvdtpSink::media_payload(rtp.data(), rtp.size(), &fr, &len, &seq), "AVDTP: a fragment: refused");
    rtp[0] = 0x8f;    // 15 CSRCs: longer than the packet
    check(!AvdtpSink::media_payload(rtp.data(), rtp.size(), &fr, &len, &seq), "AVDTP: CSRCs beyond the packet: refused");
    // (found by fuzz_bt) padding larger than the packet, with CSRCs beyond it: refused, nothing read past the end
    B pad = {0xaf, 0x60, 0x00, 0x01, 0, 0, 0, 0, 0, 0, 0, 1, 0xff};
    check(!AvdtpSink::media_payload(pad.data(), pad.size(), &fr, &len, &seq), "AVDTP: padding beyond the packet: refused");
    pad[0] = 0xa0;
    check(!AvdtpSink::media_payload(pad.data(), pad.size(), &fr, &len, &seq), "AVDTP: padding into the header: refused");
}

// The corners a real phone may reach: rates the Link does not offer, fragments, abort for another endpoint,
// suspend/start cycles, a close then a new configuration, a reconfiguration with more than the codec
static void test_avdtp_cycles() {
    AvdtpSink a;
    AvdtpSink::Event ev;
    auto av = [&](const B& m) { return a.handle(m.data(), m.size(), &ev); };
    const B setconf = {0x40, 0x03, 0x04, 0x0c, 0x01, 0x00, 0x07, 0x06, 0x00, 0x00, 0x21, 0x15, 0x02, 53, 0x08, 0x00};
    B r32 = setconf;
    r32[10] = 0x41;   // 32 kHz joint stereo
    check(av(r32) == str({0x43, 0x03, 0x07, 0xc4}) && a.state() == AvdtpSink::State::IDLE,
          "AVDTP: 32 kHz (not offered): NOT_SUPPORTED_SAMPLING_FREQUENCY");
    check(av({0x44, 0x03, 0x02, 0x04}).empty(), "AVDTP: a fragment's start: dropped, no answer");
    check(av({0x48, 0x00}).empty(), "AVDTP: a fragment's continuation: dropped");
    check(av(setconf) == str({0x42, 0x03}) && av({0x50, 0x06, 0x04}) == str({0x52, 0x06}), "AVDTP: configured, open");
    check(av({0x60, 0x0a, 0x08}).empty() && a.state() == AvdtpSink::State::OPEN,
          "AVDTP: abort for another endpoint: no answer, the stream kept");
    bool cycles = true;
    for (int i = 0; i < 3; i++) {
        cycles = cycles && av({0x70, 0x07, 0x04}) == str({0x72, 0x07}) && ev == AvdtpSink::Event::STARTED;
        cycles = cycles && av({0x80, 0x09, 0x04}) == str({0x82, 0x09}) && ev == AvdtpSink::Event::SUSPENDED;
    }
    check(cycles && a.state() == AvdtpSink::State::OPEN, "AVDTP: start and suspend, three times");
    check(av({0x90, 0x05, 0x04, 0x07, 0x06, 0x00, 0x00, 0x12, 0x15, 0x02, 40, 0x08, 0x00}) == str({0x93, 0x05, 0x08, 0x1a}),
          "AVDTP: a reconfiguration with delay reporting in it: INVALID_CAPABILITIES");
    check(av({0xa0, 0x08, 0x04}) == str({0xa2, 0x08}) && a.state() == AvdtpSink::State::IDLE, "AVDTP: close");
    check(av(setconf) == str({0x42, 0x03}) && ev == AvdtpSink::Event::CONFIGURED && a.rate() == 44100,
          "AVDTP: configured again after the close");
}

static std::string avc(Avrcp& a, const B& m, int* vol) { return a.handle(m.data(), m.size(), vol); }

static void test_avrcp() {
    Avrcp a;
    int vol;
    a.set_volume(0x30);
    // GetCapabilities (STATUS, panel, vendor dependent, BT SIG, PDU 0x10, single, 1 byte: events)
    std::string r = avc(a, {0x30, 0x11, 0x0e, 0x01, 0x48, 0x00, 0x00, 0x19, 0x58, 0x10, 0x00, 0x00, 0x01, 0x03}, &vol);
    check(r == str({0x32, 0x11, 0x0e, 0x0c, 0x48, 0x00, 0x00, 0x19, 0x58, 0x10, 0x00, 0x00, 0x03, 0x03, 0x01, 0x0d}),
          "AVRCP: the events it notifies: volume changed");
    // RegisterNotification volume changed (NOTIFY): INTERIM with the volume
    r = avc(a, {0x40, 0x11, 0x0e, 0x03, 0x48, 0x00, 0x00, 0x19, 0x58, 0x31, 0x00, 0x00, 0x05, 0x0d, 0, 0, 0, 0}, &vol);
    check(r == str({0x42, 0x11, 0x0e, 0x0f, 0x48, 0x00, 0x00, 0x19, 0x58, 0x31, 0x00, 0x00, 0x02, 0x0d, 0x30}),
          "AVRCP: volume notification registered (interim: 0x30)");
    // SetAbsoluteVolume 0x50 (CONTROL)
    r = avc(a, {0x50, 0x11, 0x0e, 0x00, 0x48, 0x00, 0x00, 0x19, 0x58, 0x50, 0x00, 0x00, 0x01, 0x50}, &vol);
    check(r == str({0x52, 0x11, 0x0e, 0x09, 0x48, 0x00, 0x00, 0x19, 0x58, 0x50, 0x00, 0x00, 0x01, 0x50}) && vol == 0x50,
          "AVRCP: the phone sets the volume (0x50)");
    check(a.volume_changed(0x50).empty(), "AVRCP: the phone's own volume not echoed");
    r = a.volume_changed(0x20);
    check(r == str({0x42, 0x11, 0x0e, 0x0d, 0x48, 0x00, 0x00, 0x19, 0x58, 0x31, 0x00, 0x00, 0x02, 0x0d, 0x20}),
          "AVRCP: the knob's change: CHANGED on the registration's label");
    check(a.volume_changed(0x21).empty(), "AVRCP: not again until the phone registers again");
    r = avc(a, {0x60, 0x11, 0x0e, 0x01, static_cast<uint8_t>(0xff), 0x30, 0xff, 0xff, 0xff, 0xff, 0xff}, &vol);
    check(r.size() == 11 && r[3] == 0x0c && r[5] == 0x30 && r[7] == 0x48, "AVRCP: unit info: a panel");
    r = avc(a, {0x70, 0x22, 0x22, 0x00}, &vol);
    check(r == str({0x73, 0x22, 0x22}), "AVRCP: another profile: invalid PID");
    r = avc(a, {0x80, 0x11, 0x0e, 0x01, 0x48, 0x00, 0x00, 0x19, 0x58, 0x20, 0x00, 0x00, 0x01, 0x00}, &vol);
    check(r.size() == 14 && r[3] == 0x0a && r[13] == 0x00, "AVRCP: an unknown PDU: rejected, invalid command");
    r = a.key(Avrcp::PLAY, false);
    check(r.size() == 8 && (static_cast<uint8_t>(r[0]) & 0x03) == 0 && r[1] == 0x11 && r[2] == 0x0e && r[3] == 0x00 &&
              r[4] == 0x48 && r[5] == 0x7c && r[6] == 0x44 && r[7] == 0,
          "AVRCP: play pressed: a pass-through command");
    r = a.key(Avrcp::PLAY, true);
    check(r.size() == 8 && static_cast<uint8_t>(r[6]) == 0xc4, "AVRCP: released: the state bit");
    r = avc(a, {0x92, 0x11, 0x0e, 0x09, 0x48, 0x7c, 0x44, 0x00}, &vol);
    check(r.empty(), "AVRCP: the phone's answer to our key: nothing");
    // keys from the phone (a source without absolute volume): volume up and down acted on when pressed
    int step = 9;
    const B up = {0xa0, 0x11, 0x0e, 0x00, 0x48, 0x7c, 0x41, 0x00};
    r = a.handle(up.data(), up.size(), &vol, &step);
    check(r == str({0xa2, 0x11, 0x0e, 0x09, 0x48, 0x7c, 0x41, 0x00}) && step == 1, "AVRCP: the phone's volume up: accepted, +1");
    const B up_rel = {0xb0, 0x11, 0x0e, 0x00, 0x48, 0x7c, 0xc1, 0x00};
    r = a.handle(up_rel.data(), up_rel.size(), &vol, &step);
    check(r.size() == 8 && r[3] == 0x09 && step == 0, "AVRCP: its release: accepted, no step");
    const B down = {0xc0, 0x11, 0x0e, 0x00, 0x48, 0x7c, 0x42, 0x00};
    r = a.handle(down.data(), down.size(), &vol, &step);
    check(step == -1, "AVRCP: volume down: -1");
    const B play = {0xd0, 0x11, 0x0e, 0x00, 0x48, 0x7c, 0x44, 0x00};
    r = a.handle(play.data(), play.size(), &vol, &step);
    check(r.size() == 8 && r[3] == 0x08 && step == 0, "AVRCP: another key from the phone: not implemented");
}

static void test_resampler() {
    DriftResampler rs;
    std::vector<int16_t> in(4800 * 2), out(6000 * 2);
    for (size_t i = 0; i < 4800; i++) {
        in[2 * i] = static_cast<int16_t>(8000 * std::sin(2 * M_PI * 1000 * i / 48000.0));
        in[2 * i + 1] = static_cast<int16_t>(i * 7 % 2001 - 1000);
    }
    size_t made = rs.process(in.data(), 4800, out.data(), 6000);
    // at a ratio of 1 the samples come through as they are, behind by the filter's half length
    const size_t lag = DriftResampler::TAPS / 2 + 1;
    bool same = made + lag >= 4800 - DriftResampler::TAPS;
    for (size_t i = lag; i < made && same; i++) same = out[2 * i] == in[2 * (i - lag)] && out[2 * i + 1] == in[2 * (i - lag) + 1];
    check(same, "resampler: a ratio of 1 passes the samples through unchanged");

    // 1.002: 1 kHz in comes out as 1002 Hz, at the same level, and 0.2 % fewer frames
    DriftResampler r2;
    r2.set_ratio(1.002);
    std::vector<int16_t> sine(48000 * 2), o2(50000 * 2);
    for (size_t i = 0; i < 48000; i++) sine[2 * i] = sine[2 * i + 1] = static_cast<int16_t>(16000 * std::sin(2 * M_PI * 1000 * i / 48000.0));
    made = r2.process(sine.data(), 48000, o2.data(), 50000);
    check(std::abs(static_cast<long>(made) - 47904) < 40, "resampler: 1.002 makes 0.2 % fewer frames (" + std::to_string(made) + ")");
    int crossings = 0;
    double peak = 0;
    for (size_t i = 2000; i + 1 < made; i++) {
        if (o2[2 * i] < 0 && o2[2 * i + 2] >= 0) crossings++;
        peak = std::max(peak, std::fabs(static_cast<double>(o2[2 * i])));
    }
    const double hz = crossings / ((made - 2001) / 48000.0);
    char m[96];
    std::snprintf(m, sizeof m, "resampler: 1 kHz played at 1.002 is %.1f Hz, peak %.0f", hz, peak);
    check(std::fabs(hz - 1002) < 2 && peak > 15800 && peak < 16200, m);
    r2.set_ratio(2.0);
    check(r2.ratio() == 1.0 + DriftResampler::MAX_DEVIATION, "resampler: the ratio kept within its limit");

    // 44.1 kHz into a 48 kHz-only output (the Sub): a second in is a second out, 1 kHz stays 1 kHz, at its level
    DriftResampler r3;
    r3.set_nominal(44100.0 / 48000.0);
    r3.reset();
    r3.set_ratio(1.0);
    std::vector<int16_t> s44(44100 * 2), o3(49000 * 2);
    for (size_t i = 0; i < 44100; i++) s44[2 * i] = s44[2 * i + 1] = static_cast<int16_t>(16000 * std::sin(2 * M_PI * 1000 * i / 44100.0));
    made = r3.process(s44.data(), 44100, o3.data(), 49000);
    check(std::abs(static_cast<long>(made) - 48000) < 40, "resampler: 44.1 to 48 kHz, 48000 frames a second (" + std::to_string(made) + ")");
    crossings = 0;
    peak = 0;
    for (size_t i = 2000; i + 1 < made; i++) {
        if (o3[2 * i] < 0 && o3[2 * i + 2] >= 0) crossings++;
        peak = std::max(peak, std::fabs(static_cast<double>(o3[2 * i])));
    }
    const double hz3 = crossings / ((made - 2001) / 48000.0);
    std::snprintf(m, sizeof m, "resampler: 1 kHz at 44.1 is %.1f Hz at 48, peak %.0f", hz3, peak);
    check(std::fabs(hz3 - 1000) < 2 && peak > 15800 && peak < 16200, m);
    r3.set_ratio(1.003);
    check(std::fabs(r3.ratio() - 44100.0 / 48000.0 * 1.003) < 1e-12, "resampler: the drift on top of the nominal ratio");
}

int main() {
    test_sdp();
    test_avdtp();
    test_avdtp_cycles();
    test_avrcp();
    test_resampler();
    std::printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails ? 1 : 0;
}
