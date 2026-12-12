// A small GATT server (Bluetooth Core 5.4, Vol 3 Part F: ATT, Part G: GATT) for setting the Link up from a phone:
// Generic Access (the device name) and one service of up to 8 characteristics with 128-bit UUIDs, readable,
// writable and notifiable as each says.  Pure: one request in, its response out, no sockets, no threads (the
// link, ble_peripheral.cpp, feeds it on its own thread; the fuzz harness feeds it bytes).
//
// What it answers: Exchange MTU, Find Information, Find By Type Value (primary services), Read By Type, Read,
// Read Blob, Read By Group Type (primary services), Write Request and Command, Prepare and Execute Write (long
// writes), and the client configuration descriptor of each notifiable characteristic.  Any other request: "request
// not supported"; commands and confirmations: nothing.  No security: Improv has none, and nothing here asks for it.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

struct GattChar {
    uint8_t uuid[16];       // least significant octet first, as on the air
    uint8_t props;          // GattServer::READ | WRITE_NR | WRITE | NOTIFY
};

class GattServer {
public:
    enum : uint8_t { READ = 0x02, WRITE_NR = 0x04, WRITE = 0x08, NOTIFY = 0x10 };
    static constexpr unsigned MAX_MTU = 517;          // the largest an attribute value ever needs, plus the opcode
    static constexpr size_t MAX_QUEUED = 1024;        // prepared writes held for one Execute Write
    static constexpr size_t MAX_PARTS = 64;           // and parts (an Improv packet fits in a few)

    GattServer(const uint8_t service_uuid[16], std::vector<GattChar> chars);

    // The values: chr is the characteristic's index, -1 the device name.  Called from handle() only
    std::function<std::string(int chr)> read;
    // A whole value written to characteristic chr (a long write once it is executed).  Called from handle() only
    std::function<void(int chr, const std::string& value)> write;

    void reset();                                       // a new link: MTU 23, nothing subscribed, nothing queued
    // One PDU from the client; *rsp gets the response, empty for none
    void handle(const uint8_t* p, size_t n, std::string* rsp);
    // A notification of characteristic chr's current value, empty if the client has not subscribed to it
    std::string notification(int chr);
    unsigned mtu() const { return mtu_.load(); }   // any thread

private:
    enum class Kind { SERVICE, DECL, VALUE, CCCD };
    struct Attr {
        uint16_t type16;            // 0: the 128-bit type below
        const uint8_t* type128;     // a characteristic's own UUID
        Kind kind;
        int chr;                    // VALUE, DECL, CCCD: the characteristic (-1: the device name); SERVICE: the last handle
        std::string fixed;          // SERVICE, DECL: the value
    };

    std::string value(const Attr& a, bool* readable);
    void error(uint8_t req, uint16_t handle, uint8_t code, std::string* rsp);
    bool writable(uint16_t handle, bool command);

    uint8_t service_[16];
    std::vector<GattChar> chars_;
    std::vector<Attr> attrs_;            // handle h is attrs_[h - 1]
    std::vector<uint16_t> value_handle_; // per characteristic
    std::vector<bool> subscribed_;
    std::atomic<unsigned> mtu_{23};
    struct Prepared { uint16_t handle, offset; std::string data; };
    std::vector<Prepared> queue_;
    size_t queued_ = 0;
};
