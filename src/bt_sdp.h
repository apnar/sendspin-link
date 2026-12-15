// sendspin-link: the Service Discovery Protocol server for Bluetooth audio (bt_audio.h), on L2CAP PSM 1.  A phone
// asks it what the Link offers before it connects anything else: an A2DP sink (the audio), an AVRCP target (the
// phone's absolute volume) and an AVRCP controller (the action button's play, pause, next, previous).
//
// No BlueZ here (it would need the Bluetooth controller to itself: ble_peripheral.h), so this is ours, from the
// Bluetooth Core specification, Vol 3 Part B: the three requests a client sends (ServiceSearch,
// ServiceAttribute, ServiceSearchAttribute), with continuation for answers longer than the client takes at once.
// Pure: bytes in, bytes out (tests/bt_proto_test.cpp, fuzz/fuzz_bt.cpp).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace sdp {

// Data elements (Vol 3 Part B 3), encoded
std::string u8(uint8_t v);
std::string u16(uint16_t v);
std::string u32(uint32_t v);
std::string uuid16(uint16_t v);
std::string text(const std::string& s);
std::string seq(const std::vector<std::string>& items);   // a data element sequence

struct Record {
    uint32_t handle = 0;
    std::vector<std::pair<uint16_t, std::string>> attrs;   // by attribute ID, ascending (each value encoded)
};

// The Link's records: A2DP sink, AVRCP target (category 2, for absolute volume), AVRCP controller (category 1)
std::vector<Record> audio_records();

class Server {
public:
    explicit Server(std::vector<Record> records) : records_(std::move(records)) {}
    // One request PDU from the client; the response PDU (an error response for anything malformed).  mtu: the
    // channel's outgoing MTU, which bounds the answer with the client's own maximum
    std::string handle(const uint8_t* p, size_t n, uint16_t mtu) const;

private:
    std::vector<Record> records_;
};

}  // namespace sdp
