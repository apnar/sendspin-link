// SDP server: see bt_sdp.h.  Section numbers are the Core specification's, Vol 3 Part B
#include "bt_sdp.h"

#include <algorithm>
#include <array>

namespace sdp {

namespace {

// 3.2: the type descriptors
enum : uint8_t { T_NIL = 0, T_UINT = 1, T_INT = 2, T_UUID = 3, T_TEXT = 4, T_BOOL = 5, T_SEQ = 6, T_ALT = 7, T_URL = 8 };
// 4.2: the PDU IDs; 4.4.1: the error codes
enum : uint8_t {
    ERROR_RSP = 0x01, SEARCH_REQ = 0x02, SEARCH_RSP = 0x03, ATTR_REQ = 0x04, ATTR_RSP = 0x05,
    SEARCH_ATTR_REQ = 0x06, SEARCH_ATTR_RSP = 0x07,
};
enum : uint16_t { E_BAD_HANDLE = 0x0002, E_SYNTAX = 0x0003, E_PDU_SIZE = 0x0004, E_CONTINUATION = 0x0005 };

std::string be16(uint16_t v) { return {static_cast<char>(v >> 8), static_cast<char>(v & 0xff)}; }
std::string be32(uint32_t v) { return be16(static_cast<uint16_t>(v >> 16)) + be16(static_cast<uint16_t>(v)); }

// A data element read from a buffer: its type, its value's bytes, and its whole length with the header
struct Elem {
    uint8_t type = 0;
    const uint8_t* data = nullptr;
    size_t len = 0, total = 0;
};

bool parse(const uint8_t* p, size_t n, Elem* e) {
    if (n < 1) return false;
    e->type = p[0] >> 3;
    const uint8_t size = p[0] & 7;
    size_t hdr = 1, len;
    if (size <= 4) {
        if (e->type == T_NIL) len = 0;
        else len = size_t{1} << size;
    } else {
        const size_t ln = size_t{1} << (size - 5);   // 1, 2 or 4 bytes of length
        if (n < 1 + ln) return false;
        len = 0;
        for (size_t i = 0; i < ln; i++) len = len << 8 | p[1 + i];
        hdr += ln;
    }
    if (len > n - hdr) return false;
    e->data = p + hdr;
    e->len = len;
    e->total = hdr + len;
    return true;
}

using Uuid = std::array<uint8_t, 16>;

// Any UUID as 128 bits (2.5.1: 16- and 32-bit ones are short forms of the Bluetooth base UUID)
bool to_uuid128(const Elem& e, Uuid* u) {
    static constexpr Uuid BASE = {0, 0, 0, 0, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0x80, 0x5f, 0x9b, 0x34, 0xfb};
    if (e.type != T_UUID) return false;
    *u = BASE;
    if (e.len == 2) {
        (*u)[2] = e.data[0];
        (*u)[3] = e.data[1];
    } else if (e.len == 4) {
        std::copy(e.data, e.data + 4, u->begin());
    } else if (e.len == 16) {
        std::copy(e.data, e.data + 16, u->begin());
    } else {
        return false;
    }
    return true;
}

// Every UUID anywhere in an encoded value (sequences walked into)
void uuids_in(const uint8_t* p, size_t n, std::vector<Uuid>* out, int depth = 0) {
    Elem e;
    while (n && parse(p, n, &e)) {
        Uuid u;
        if (to_uuid128(e, &u)) out->push_back(u);
        else if ((e.type == T_SEQ || e.type == T_ALT) && depth < 8) uuids_in(e.data, e.len, out, depth + 1);
        p += e.total;
        n -= e.total;
    }
}

bool matches(const Record& r, const std::vector<Uuid>& pattern) {
    std::vector<Uuid> have;
    have.reserve(16);
    for (const auto& [id, value] : r.attrs) uuids_in(reinterpret_cast<const uint8_t*>(value.data()), value.size(), &have);
    for (const Uuid& want : pattern)
        if (std::find(have.begin(), have.end(), want) == have.end()) return false;
    return true;
}

// A sequence of UUIDs (the search pattern: 1 to 12 of them, 4.5.1)
bool read_pattern(const uint8_t* p, size_t n, size_t* used, std::vector<Uuid>* out) {
    Elem e;
    if (!parse(p, n, &e) || e.type != T_SEQ) return false;
    const uint8_t* q = e.data;
    size_t left = e.len;
    Elem u;
    while (left) {
        Uuid v;
        if (!parse(q, left, &u) || !to_uuid128(u, &v)) return false;
        out->push_back(v);
        q += u.total;
        left -= u.total;
    }
    *used = e.total;
    return !out->empty() && out->size() <= 12;
}

// A sequence of attribute IDs (uint16) and ranges (uint32: first in the high half, last in the low) (4.6.1)
bool read_ids(const uint8_t* p, size_t n, size_t* used, std::vector<std::pair<uint16_t, uint16_t>>* out) {
    Elem e;
    if (!parse(p, n, &e) || e.type != T_SEQ) return false;
    const uint8_t* q = e.data;
    size_t left = e.len;
    Elem a;
    while (left) {
        if (!parse(q, left, &a) || a.type != T_UINT) return false;
        if (a.len == 2) {
            const auto id = static_cast<uint16_t>(a.data[0] << 8 | a.data[1]);
            out->emplace_back(id, id);
        } else if (a.len == 4) {
            out->emplace_back(static_cast<uint16_t>(a.data[0] << 8 | a.data[1]),
                              static_cast<uint16_t>(a.data[2] << 8 | a.data[3]));
        } else {
            return false;
        }
        q += a.total;
        left -= a.total;
    }
    *used = e.total;
    return !out->empty();
}

// The record's attributes the ID list asks for, as a sequence of ID / value pairs ("" when none)
std::string attribute_list(const Record& r, const std::vector<std::pair<uint16_t, uint16_t>>& ids) {
    std::vector<std::string> items;
    for (const auto& [id, value] : r.attrs)
        for (const auto& [lo, hi] : ids)
            if (id >= lo && id <= hi) {
                items.push_back(u16(id));
                items.push_back(value);
                break;
            }
    return seq(items);
}

std::string pdu(uint8_t id, uint16_t tid, const std::string& params) {
    return std::string(1, static_cast<char>(id)) + be16(tid) + be16(static_cast<uint16_t>(params.size())) + params;
}

std::string error(uint16_t tid, uint16_t code) { return pdu(ERROR_RSP, tid, be16(code)); }

}  // namespace

std::string u8(uint8_t v) { return {static_cast<char>(T_UINT << 3 | 0), static_cast<char>(v)}; }
std::string u16(uint16_t v) { return std::string(1, static_cast<char>(T_UINT << 3 | 1)) + be16(v); }
std::string u32(uint32_t v) { return std::string(1, static_cast<char>(T_UINT << 3 | 2)) + be32(v); }
std::string uuid16(uint16_t v) { return std::string(1, static_cast<char>(T_UUID << 3 | 1)) + be16(v); }

namespace {
std::string sized(uint8_t type, const std::string& body) {
    if (body.size() < 256) return std::string{static_cast<char>(type << 3 | 5), static_cast<char>(body.size())} + body;
    return std::string(1, static_cast<char>(type << 3 | 6)) + be16(static_cast<uint16_t>(body.size())) + body;
}
}  // namespace

std::string text(const std::string& s) { return sized(T_TEXT, s); }

std::string seq(const std::vector<std::string>& items) {
    std::string body;
    for (const auto& i : items) body += i;
    return sized(T_SEQ, body);
}

std::vector<Record> audio_records() {
    // The assigned numbers: L2CAP 0x0100, AVDTP 0x0019, AVCTP 0x0017 (protocols); Audio Sink 0x110B, A/V Remote
    // Control Target 0x110C, A/V Remote Control 0x110E, ...Controller 0x110F, Advanced Audio Distribution 0x110D,
    // Public Browse Root 0x1002 (service classes).  Attributes: 0x0000 handle, 0x0001 service classes, 0x0004
    // protocols, 0x0005 browse groups, 0x0006 language base, 0x0009 profiles, 0x0100 service name (with the
    // language base 0x0100), 0x0311 supported features
    const std::string browse = seq({uuid16(0x1002)});
    const std::string lang = seq({u16(0x656e), u16(0x006a), u16(0x0100)});   // "en", UTF-8, names at 0x0100
    const std::string avctp = seq({seq({uuid16(0x0100), u16(0x0017)}), seq({uuid16(0x0017), u16(0x0104)})});
    std::vector<Record> v;
    v.push_back({0x00010001,
                 {{0x0000, u32(0x00010001)},
                  {0x0001, seq({uuid16(0x110b)})},
                  {0x0004, seq({seq({uuid16(0x0100), u16(0x0019)}), seq({uuid16(0x0019), u16(0x0103)})})},
                  {0x0005, browse},
                  {0x0006, lang},
                  {0x0009, seq({seq({uuid16(0x110d), u16(0x0103)})})},   // A2DP 1.3
                  {0x0100, text("Audio Sink")},
                  {0x0311, u16(0x000a)}}});                               // a speaker, an amplifier
    v.push_back({0x00010002,
                 {{0x0000, u32(0x00010002)},
                  {0x0001, seq({uuid16(0x110c)})},
                  {0x0004, avctp},
                  {0x0005, browse},
                  {0x0006, lang},
                  {0x0009, seq({seq({uuid16(0x110e), u16(0x0105)})})},   // AVRCP 1.5 (absolute volume: 1.4 on)
                  {0x0100, text("AVRCP Target")},
                  {0x0311, u16(0x0002)}}});                               // category 2: a monitor/amplifier
    v.push_back({0x00010003,
                 {{0x0000, u32(0x00010003)},
                  {0x0001, seq({uuid16(0x110e), uuid16(0x110f)})},
                  {0x0004, avctp},
                  {0x0005, browse},
                  {0x0006, lang},
                  {0x0009, seq({seq({uuid16(0x110e), u16(0x0105)})})},
                  {0x0100, text("AVRCP Controller")},
                  {0x0311, u16(0x0001)}}});                               // category 1: player controls
    return v;
}

std::string Server::handle(const uint8_t* p, size_t n, uint16_t mtu) const {
    if (n < 5) return error(0, E_PDU_SIZE);
    const uint8_t id = p[0];
    const auto tid = static_cast<uint16_t>(p[1] << 8 | p[2]);
    const size_t plen = static_cast<size_t>(p[3] << 8 | p[4]);
    if (plen != n - 5) return error(tid, E_PDU_SIZE);
    const uint8_t* q = p + 5;
    size_t left = plen, used = 0;
    if (mtu < 48) mtu = 48;   // (L2CAP's minimum for BR/EDR)

    // The continuation state at the end: ours is 2 bytes, an offset into the whole answer
    auto read_cont = [&](size_t* offset) {
        if (left < 1 || left != size_t{1} + q[0]) return false;
        if (q[0] == 0) { *offset = 0; return true; }
        if (q[0] != 2) return false;
        *offset = static_cast<size_t>(q[1] << 8 | q[2]);
        return true;
    };

    if (id == SEARCH_REQ) {
        std::vector<Uuid> pattern;
        if (!read_pattern(q, left, &used, &pattern) || left - used < 2) return error(tid, E_SYNTAX);
        q += used;
        left -= used;
        const auto max = static_cast<uint16_t>(q[0] << 8 | q[1]);
        q += 2;
        left -= 2;
        size_t offset;
        if (!read_cont(&offset) || offset) return error(tid, E_CONTINUATION);   // (never more than one answer)
        std::string handles;
        uint16_t count = 0;
        for (const auto& r : records_)
            if (count < max && matches(r, pattern)) {
                handles += be32(r.handle);
                count++;
            }
        return pdu(SEARCH_RSP, tid, be16(count) + be16(count) + handles + std::string(1, '\0'));
    }

    if (id != ATTR_REQ && id != SEARCH_ATTR_REQ) return error(tid, E_SYNTAX);
    std::string whole;
    std::vector<std::pair<uint16_t, uint16_t>> ids;
    if (id == ATTR_REQ) {
        if (left < 6) return error(tid, E_SYNTAX);
        const uint32_t handle = static_cast<uint32_t>(q[0]) << 24 | q[1] << 16 | q[2] << 8 | q[3];
        const auto max = static_cast<uint16_t>(q[4] << 8 | q[5]);
        q += 6;
        left -= 6;
        if (max < 7 || !read_ids(q, left, &used, &ids)) return error(tid, E_SYNTAX);
        q += used;
        left -= used;
        const Record* rec = nullptr;
        for (const auto& r : records_)
            if (r.handle == handle) rec = &r;
        if (!rec) return error(tid, E_BAD_HANDLE);
        whole = attribute_list(*rec, ids);
        size_t offset;
        if (!read_cont(&offset) || offset >= whole.size()) return error(tid, E_CONTINUATION);
        const size_t room = std::min<size_t>(max, mtu - 5 - 2 - 3);
        const std::string part = whole.substr(offset, room);
        const size_t next = offset + part.size();
        const std::string cont = next < whole.size() ? std::string(1, '\2') + be16(static_cast<uint16_t>(next))
                                                     : std::string(1, '\0');
        return pdu(ATTR_RSP, tid, be16(static_cast<uint16_t>(part.size())) + part + cont);
    }

    std::vector<Uuid> pattern;
    if (!read_pattern(q, left, &used, &pattern) || left - used < 2) return error(tid, E_SYNTAX);
    q += used;
    left -= used;
    const auto max = static_cast<uint16_t>(q[0] << 8 | q[1]);
    q += 2;
    left -= 2;
    if (max < 7 || !read_ids(q, left, &used, &ids)) return error(tid, E_SYNTAX);
    q += used;
    left -= used;
    std::vector<std::string> lists;
    for (const auto& r : records_)
        if (matches(r, pattern)) {
            std::string l = attribute_list(r, ids);
            if (l.size() > 2) lists.push_back(std::move(l));   // (a record with none of the attributes: left out)
        }
    whole = seq(lists);
    size_t offset;
    if (!read_cont(&offset) || offset >= whole.size()) return error(tid, E_CONTINUATION);
    const size_t room = std::min<size_t>(max, mtu - 5 - 2 - 3);
    const std::string part = whole.substr(offset, room);
    const size_t next = offset + part.size();
    const std::string cont =
        next < whole.size() ? std::string(1, '\2') + be16(static_cast<uint16_t>(next)) : std::string(1, '\0');
    return pdu(SEARCH_ATTR_RSP, tid, be16(static_cast<uint16_t>(part.size())) + part + cont);
}

}  // namespace sdp
