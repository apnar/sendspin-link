// AVRCP: see avrcp.h.  Section numbers are the AVRCP specification's (v1.5)
#include "avrcp.h"

namespace {

constexpr uint16_t PID = 0x110e;                 // A/V Remote Control, the profile in every AVCTP header
// AV/C command types and response codes
enum : uint8_t { CONTROL = 0x0, STATUS = 0x1, NOTIFY = 0x3,
                 NOT_IMPLEMENTED = 0x8, ACCEPTED = 0x9, REJECTED = 0xa, STABLE = 0xc, CHANGED = 0xd, INTERIM = 0xf };
constexpr uint8_t PANEL = 0x09 << 3;             // subunit type panel, ID 0
enum : uint8_t { VENDOR_DEPENDENT = 0x00, UNIT_INFO = 0x30, SUBUNIT_INFO = 0x31, PASS_THROUGH = 0x7c };
// 6.x: PDU IDs, events, error codes
enum : uint8_t { GET_CAPABILITIES = 0x10, REGISTER_NOTIFICATION = 0x31, SET_ABSOLUTE_VOLUME = 0x50 };
enum : uint8_t { EVENT_VOLUME_CHANGED = 0x0d };
enum : uint8_t { E_INVALID_COMMAND = 0x00, E_INVALID_PARAMETER = 0x01, E_PARAMETER_CONTENT = 0x02 };
constexpr char BT_SIG[3] = {0x00, 0x19, 0x58};   // the Bluetooth SIG's company ID

std::string avctp(uint8_t label, bool response) {
    return {static_cast<char>(label << 4 | (response ? 2 : 0)), static_cast<char>(PID >> 8), static_cast<char>(PID & 0xff)};
}

// A vendor-dependent (AVRCP-specific) PDU's AV/C operands: company, PDU ID, packet type single, parameters
std::string vendor(uint8_t pdu, const std::string& params) {
    return std::string(BT_SIG, 3) + std::string{static_cast<char>(pdu), 0, static_cast<char>(params.size() >> 8),
                                                static_cast<char>(params.size() & 0xff)} + params;
}

}  // namespace

void Avrcp::reset() {
    registered_ = false;
    reg_label_ = 0;
}

std::string Avrcp::handle(const uint8_t* p, size_t n, int* volume, int* step) {
    *volume = -1;
    if (step) *step = 0;
    // AVCTP (single packets only: the phone's commands are short): label, packet type, C/R, IPID; the profile ID
    if (n < 3 || ((p[0] >> 2) & 3) != 0) return "";
    const uint8_t label = p[0] >> 4;
    if (p[0] & 2) return "";                       // a response (to our keys): nothing to do
    // another profile: its PID back, "invalid PID" (IPID) set
    if ((p[1] << 8 | p[2]) != PID) return {static_cast<char>(label << 4 | 3), static_cast<char>(p[1]), static_cast<char>(p[2])};
    if (n < 6) return "";
    const uint8_t ctype = p[3] & 0x0f, subunit = p[4], opcode = p[5];
    const uint8_t* op = p + 6;
    const size_t olen = n - 6;
    auto reply = [&](uint8_t code, const std::string& operands) {
        return avctp(label, true) + std::string{static_cast<char>(code), static_cast<char>(subunit),
                                                static_cast<char>(opcode)} + operands;
    };
    auto echo = [&](uint8_t code) { return reply(code, std::string(reinterpret_cast<const char*>(op), olen)); };

    if (opcode == UNIT_INFO) {
        // 7, then the unit: a panel, and a company ID
        return reply(STABLE, std::string{0x07, static_cast<char>(PANEL)} + std::string(BT_SIG, 3));
    }
    if (opcode == SUBUNIT_INFO) {
        // page 0, extension 7; one panel subunit (max ID 0), the rest of the page unused
        return reply(STABLE, std::string{0x07, static_cast<char>(PANEL), '\xff', '\xff', '\xff'});
    }
    if (opcode == PASS_THROUGH) {
        // a speaker's keys (category 2): volume up and down, acted on when pressed; the rest not implemented
        if (olen < 2 || ctype != CONTROL || subunit != PANEL) return echo(REJECTED);
        const uint8_t id = op[0] & 0x7f;
        if (id != Key::VOLUME_UP && id != Key::VOLUME_DOWN) return echo(NOT_IMPLEMENTED);
        if (step && !(op[0] & 0x80)) *step = id == Key::VOLUME_UP ? 1 : -1;
        return echo(ACCEPTED);
    }
    if (opcode != VENDOR_DEPENDENT || subunit != PANEL) return echo(NOT_IMPLEMENTED);
    if (olen < 7 || op[0] != BT_SIG[0] || op[1] != BT_SIG[1] || op[2] != BT_SIG[2]) return echo(NOT_IMPLEMENTED);
    const uint8_t pdu = op[3];
    const size_t plen = static_cast<size_t>(op[5] << 8 | op[6]);
    const uint8_t* par = op + 7;
    auto rejected = [&](uint8_t err) { return reply(REJECTED, vendor(pdu, std::string(1, static_cast<char>(err)))); };
    if ((op[4] & 3) != 0 || plen != olen - 7) return rejected(E_INVALID_PARAMETER);   // (fragments: none taken)

    switch (pdu) {
        case GET_CAPABILITIES:
            if (ctype != STATUS || plen < 1) return rejected(E_INVALID_PARAMETER);
            if (par[0] == 0x02) return reply(STABLE, vendor(pdu, std::string{0x02, 1} + std::string(BT_SIG, 3)));
            if (par[0] == 0x03) return reply(STABLE, vendor(pdu, std::string{0x03, 1, EVENT_VOLUME_CHANGED}));
            return rejected(E_INVALID_PARAMETER);
        case REGISTER_NOTIFICATION:
            if (ctype != NOTIFY || plen < 5) return rejected(E_INVALID_PARAMETER);
            if (par[0] != EVENT_VOLUME_CHANGED) return rejected(E_INVALID_PARAMETER);
            registered_ = true;
            reg_label_ = label;
            return reply(INTERIM, vendor(pdu, std::string{EVENT_VOLUME_CHANGED, static_cast<char>(volume_)}));
        case SET_ABSOLUTE_VOLUME:
            if (ctype != CONTROL || plen < 1) return rejected(E_INVALID_PARAMETER);
            volume_ = par[0] & 0x7f;
            *volume = volume_;
            return reply(ACCEPTED, vendor(pdu, std::string(1, static_cast<char>(volume_))));
        default:
            return rejected(E_INVALID_COMMAND);
    }
}

std::string Avrcp::volume_changed(uint8_t v) {
    v &= 0x7f;
    if (v == volume_) return "";
    volume_ = v;
    if (!registered_) return "";
    registered_ = false;   // (a notification is answered once: the phone registers again)
    return avctp(reg_label_, true) + std::string{static_cast<char>(CHANGED), static_cast<char>(PANEL),
                                                 static_cast<char>(VENDOR_DEPENDENT)} +
           vendor(REGISTER_NOTIFICATION, std::string{EVENT_VOLUME_CHANGED, static_cast<char>(volume_)});
}

std::string Avrcp::command(uint8_t ctype, uint8_t opcode, const std::string& operands) {
    label_ = static_cast<uint8_t>((label_ + 1) & 0x0f);
    return avctp(label_, false) + std::string{static_cast<char>(ctype), static_cast<char>(PANEL),
                                              static_cast<char>(opcode)} + operands;
}

std::string Avrcp::key(Key k, bool released) {
    // a CONTROL pass-through with no data (AV/C panel subunit); the state bit says released
    return command(CONTROL, PASS_THROUGH, std::string{static_cast<char>(released ? (k | 0x80) : k), 0});
}
