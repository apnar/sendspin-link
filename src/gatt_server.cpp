// GATT server: see gatt_server.h
#include "gatt_server.h"

#include <algorithm>
#include <cstring>

namespace {

enum : uint8_t {
    ERROR_RSP = 0x01, MTU_REQ = 0x02, MTU_RSP = 0x03, FIND_INFO_REQ = 0x04, FIND_INFO_RSP = 0x05,
    FIND_BY_TYPE_REQ = 0x06, FIND_BY_TYPE_RSP = 0x07, READ_BY_TYPE_REQ = 0x08, READ_BY_TYPE_RSP = 0x09,
    READ_REQ = 0x0a, READ_RSP = 0x0b, READ_BLOB_REQ = 0x0c, READ_BLOB_RSP = 0x0d, READ_GROUP_REQ = 0x10,
    READ_GROUP_RSP = 0x11, WRITE_REQ = 0x12, WRITE_RSP = 0x13, PREPARE_REQ = 0x16, PREPARE_RSP = 0x17,
    EXECUTE_REQ = 0x18, EXECUTE_RSP = 0x19, VALUE_NTF = 0x1b, CONFIRM = 0x1e, WRITE_CMD = 0x52,
};
enum : uint8_t {
    E_INVALID_HANDLE = 0x01, E_READ_NOT_PERMITTED = 0x02, E_WRITE_NOT_PERMITTED = 0x03, E_INVALID_PDU = 0x04,
    E_NOT_SUPPORTED = 0x06, E_INVALID_OFFSET = 0x07, E_QUEUE_FULL = 0x09, E_NOT_FOUND = 0x0a,
    E_INVALID_LENGTH = 0x0d, E_UNSUPPORTED_GROUP = 0x10,
};
constexpr uint16_t PRIMARY = 0x2800, CHARACTERISTIC = 0x2803, CCC = 0x2902, DEVICE_NAME = 0x2a00, APPEARANCE = 0x2a01;
constexpr size_t MAX_VALUE = 512;   // an attribute value's longest (Vol 3 Part F 3.2.9)

uint16_t le16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | p[1] << 8); }
void put16(std::string* s, uint16_t v) { s->push_back(static_cast<char>(v & 0xff)); s->push_back(static_cast<char>(v >> 8)); }

// A 128-bit UUID that is the Bluetooth base UUID with a 16-bit one in it: that one, else 0
uint16_t short_of(const uint8_t* u) {
    static const uint8_t base[12] = {0xfb, 0x34, 0x9b, 0x5f, 0x80, 0x00, 0x00, 0x80, 0x00, 0x10, 0x00, 0x00};
    if (std::memcmp(u, base, 12) != 0 || u[14] || u[15]) return 0;
    return le16(u + 12);
}

}  // namespace

GattServer::GattServer(const uint8_t service_uuid[16], std::vector<GattChar> chars) : chars_(std::move(chars)) {
    std::memcpy(service_, service_uuid, 16);
    auto decl = [](uint8_t props, uint16_t handle, const uint8_t* uuid, size_t n) {
        std::string v(1, static_cast<char>(props));
        put16(&v, handle);
        v.append(reinterpret_cast<const char*>(uuid), n);
        return v;
    };
    // Generic Access: the device name and the appearance (unknown), both read-only
    static const uint8_t gap[2] = {0x00, 0x18}, name[2] = {0x00, 0x2a}, appearance[2] = {0x01, 0x2a};
    attrs_.push_back({PRIMARY, nullptr, Kind::SERVICE, 5, std::string(reinterpret_cast<const char*>(gap), 2)});
    attrs_.push_back({CHARACTERISTIC, nullptr, Kind::DECL, -1, decl(READ, 3, name, 2)});
    attrs_.push_back({DEVICE_NAME, nullptr, Kind::VALUE, -1, ""});
    attrs_.push_back({CHARACTERISTIC, nullptr, Kind::DECL, -2, decl(READ, 5, appearance, 2)});
    attrs_.push_back({APPEARANCE, nullptr, Kind::VALUE, -2, std::string(2, '\0')});
    // the service
    size_t svc = attrs_.size();
    attrs_.push_back({PRIMARY, nullptr, Kind::SERVICE, 0, std::string(reinterpret_cast<const char*>(service_), 16)});
    for (size_t i = 0; i < chars_.size(); i++) {
        const int c = static_cast<int>(i);
        const auto vh = static_cast<uint16_t>(attrs_.size() + 2);
        attrs_.push_back({CHARACTERISTIC, nullptr, Kind::DECL, c, decl(chars_[i].props, vh, chars_[i].uuid, 16)});
        attrs_.push_back({0, chars_[i].uuid, Kind::VALUE, c, ""});
        value_handle_.push_back(vh);
        if (chars_[i].props & NOTIFY) attrs_.push_back({CCC, nullptr, Kind::CCCD, c, ""});
    }
    attrs_[svc].chr = static_cast<int>(attrs_.size());   // the service's last handle
    subscribed_.assign(chars_.size(), false);
}

void GattServer::reset() {
    mtu_.store(23);
    subscribed_.assign(chars_.size(), false);
    queue_.clear();
    queued_ = 0;
}

std::string GattServer::value(const Attr& a, bool* readable) {
    *readable = true;
    switch (a.kind) {
        case Kind::SERVICE:
        case Kind::DECL:
            return a.fixed;
        case Kind::CCCD:
            return std::string(subscribed_[static_cast<size_t>(a.chr)] ? "\x01\x00" : "\x00\x00", 2);
        case Kind::VALUE:
            if (a.chr == -2) return a.fixed;
            if (a.chr >= 0 && !(chars_[static_cast<size_t>(a.chr)].props & READ)) { *readable = false; return ""; }
            return read ? read(a.chr) : std::string();
    }
    return "";
}

void GattServer::error(uint8_t req, uint16_t handle, uint8_t code, std::string* rsp) {
    rsp->assign(1, static_cast<char>(ERROR_RSP));
    rsp->push_back(static_cast<char>(req));
    put16(rsp, handle);
    rsp->push_back(static_cast<char>(code));
}

bool GattServer::writable(uint16_t handle, bool command) {
    if (handle == 0 || handle > attrs_.size()) return false;
    const Attr& a = attrs_[handle - 1];
    if (a.kind == Kind::CCCD) return true;
    if (a.kind != Kind::VALUE || a.chr < 0) return false;
    return chars_[static_cast<size_t>(a.chr)].props & (command ? WRITE_NR : WRITE);
}

void GattServer::handle(const uint8_t* p, size_t n, std::string* rsp) {
    rsp->clear();
    if (n < 1) return;
    const uint8_t op = p[0];
    // longer than the MTU agreed is no valid PDU (Vol 3 Part F 3.2.8); a request gets "invalid PDU", which also keeps
    // every echo (Prepare Write's) within the MTU
    if (n > mtu_) {
        if (!(op & 0x40) && op != CONFIRM) error(op, 0, E_INVALID_PDU, rsp);
        return;
    }
    const size_t count = attrs_.size();
    auto range = [&](uint16_t* start, uint16_t* end) {
        *start = le16(p + 1);
        *end = le16(p + 3);
        if (*start == 0 || *start > *end) { error(op, *start, E_INVALID_HANDLE, rsp); return false; }
        if (*end > count) *end = static_cast<uint16_t>(count);
        return true;
    };
    switch (op) {
        case MTU_REQ: {
            if (n != 3) { error(op, 0, E_INVALID_PDU, rsp); return; }
            mtu_.store(std::max(23u, std::min<unsigned>(le16(p + 1), MAX_MTU)), std::memory_order_relaxed);
            rsp->assign(1, static_cast<char>(MTU_RSP));
            put16(rsp, MAX_MTU);
            return;
        }
        case FIND_INFO_REQ: {
            uint16_t s, e;
            if (n != 5) { error(op, 0, E_INVALID_PDU, rsp); return; }
            if (!range(&s, &e)) return;
            int format = 0;
            rsp->assign(2, '\0');
            (*rsp)[0] = static_cast<char>(FIND_INFO_RSP);
            for (uint16_t h = s; h <= e && h <= count; h++) {
                const Attr& a = attrs_[h - 1];
                const int f = a.type16 ? 1 : 2;
                if (!format) format = f;
                if (f != format || rsp->size() + 2 + (f == 1 ? 2 : 16) > mtu_) break;
                put16(rsp, h);
                if (f == 1) put16(rsp, a.type16);
                else rsp->append(reinterpret_cast<const char*>(a.type128), 16);
                if (h == 0xffff) break;
            }
            if (!format) { error(op, s, E_NOT_FOUND, rsp); return; }
            (*rsp)[1] = static_cast<char>(format);
            return;
        }
        case FIND_BY_TYPE_REQ: {
            uint16_t s, e;
            if (n < 7) { error(op, 0, E_INVALID_PDU, rsp); return; }
            if (!range(&s, &e)) return;
            const std::string want(reinterpret_cast<const char*>(p + 7), n - 7);
            rsp->assign(1, static_cast<char>(FIND_BY_TYPE_RSP));
            if (le16(p + 5) == PRIMARY) {
                for (uint16_t h = s; h <= e; h++) {
                    const Attr& a = attrs_[h - 1];
                    if (a.kind != Kind::SERVICE || a.fixed != want) continue;
                    if (rsp->size() + 4 > mtu_) break;
                    put16(rsp, h);
                    put16(rsp, static_cast<uint16_t>(a.chr));
                }
            }
            if (rsp->size() == 1) error(op, s, E_NOT_FOUND, rsp);
            return;
        }
        case READ_BY_TYPE_REQ:
        case READ_GROUP_REQ: {
            uint16_t s, e;
            if (n != 7 && n != 21) { error(op, 0, E_INVALID_PDU, rsp); return; }
            if (!range(&s, &e)) return;
            const uint16_t t16 = n == 7 ? le16(p + 5) : short_of(p + 5);
            const uint8_t* t128 = n == 21 ? p + 5 : nullptr;
            const bool group = op == READ_GROUP_REQ;
            if (group && t16 != PRIMARY) { error(op, s, E_UNSUPPORTED_GROUP, rsp); return; }
            rsp->assign(2, '\0');
            (*rsp)[0] = static_cast<char>(group ? READ_GROUP_RSP : READ_BY_TYPE_RSP);
            size_t entry = 0;
            for (uint16_t h = s; h <= e; h++) {
                const Attr& a = attrs_[h - 1];
                const bool match = a.type16 ? (t16 && a.type16 == t16)
                                            : (t128 && !t16 && std::memcmp(a.type128, t128, 16) == 0);
                if (!match) continue;
                bool readable;
                std::string v = value(a, &readable);
                if (!readable) {
                    if (!entry) { error(op, h, E_READ_NOT_PERMITTED, rsp); return; }
                    break;
                }
                const size_t head = group ? 4 : 2;
                v.resize(std::min(v.size(), std::min<size_t>(mtu_ - 2 - head, 255 - head)));
                if (!entry) entry = head + v.size();
                if (head + v.size() != entry || rsp->size() + entry > mtu_) break;
                put16(rsp, h);
                if (group) put16(rsp, static_cast<uint16_t>(a.chr));
                rsp->append(v);
            }
            if (!entry) { error(op, s, E_NOT_FOUND, rsp); return; }
            (*rsp)[1] = static_cast<char>(entry);
            return;
        }
        case READ_REQ:
        case READ_BLOB_REQ: {
            if (n != (op == READ_REQ ? 3u : 5u)) { error(op, 0, E_INVALID_PDU, rsp); return; }
            const uint16_t h = le16(p + 1);
            if (h == 0 || h > count) { error(op, h, E_INVALID_HANDLE, rsp); return; }
            bool readable;
            std::string v = value(attrs_[h - 1], &readable);
            if (!readable) { error(op, h, E_READ_NOT_PERMITTED, rsp); return; }
            const size_t off = op == READ_REQ ? 0 : le16(p + 3);
            if (off > v.size()) { error(op, h, E_INVALID_OFFSET, rsp); return; }
            rsp->assign(1, static_cast<char>(op == READ_REQ ? READ_RSP : READ_BLOB_RSP));
            rsp->append(v, off, mtu_ - 1);
            return;
        }
        case WRITE_REQ:
        case WRITE_CMD: {
            const bool cmd = op == WRITE_CMD;
            if (n < 3) { if (!cmd) error(op, 0, E_INVALID_PDU, rsp); return; }
            const uint16_t h = le16(p + 1);
            const std::string v(reinterpret_cast<const char*>(p + 3), n - 3);
            if (h == 0 || h > count) { if (!cmd) error(op, h, E_INVALID_HANDLE, rsp); return; }
            if (!writable(h, cmd)) {
                if (!cmd) error(op, h, E_WRITE_NOT_PERMITTED, rsp);
                return;
            }
            const Attr& a = attrs_[h - 1];
            if (a.kind == Kind::CCCD) {
                if (v.size() != 2) { if (!cmd) error(op, h, E_INVALID_LENGTH, rsp); return; }
                // notifications only (bit 0): no characteristic here indicates, so bit 1 alone subscribes to nothing
                subscribed_[static_cast<size_t>(a.chr)] = (le16(p + 3) & 0x0001) != 0;
            } else {
                if (v.size() > MAX_VALUE) { if (!cmd) error(op, h, E_INVALID_LENGTH, rsp); return; }
                if (write) write(a.chr, v);
            }
            if (!cmd) rsp->assign(1, static_cast<char>(WRITE_RSP));
            return;
        }
        case PREPARE_REQ: {
            if (n < 5) { error(op, 0, E_INVALID_PDU, rsp); return; }
            const uint16_t h = le16(p + 1), off = le16(p + 3);
            if (h == 0 || h > count) { error(op, h, E_INVALID_HANDLE, rsp); return; }
            if (!writable(h, false) || attrs_[h - 1].kind != Kind::VALUE) { error(op, h, E_WRITE_NOT_PERMITTED, rsp); return; }
            // bytes and parts both bounded: a part with no data costs an entry too
            if (queued_ + (n - 5) > MAX_QUEUED || queue_.size() >= MAX_PARTS) { error(op, h, E_QUEUE_FULL, rsp); return; }
            queue_.push_back({h, off, std::string(reinterpret_cast<const char*>(p + 5), n - 5)});
            queued_ += n - 5;
            rsp->assign(reinterpret_cast<const char*>(p), n);
            (*rsp)[0] = static_cast<char>(PREPARE_RSP);
            return;
        }
        case EXECUTE_REQ: {
            if (n != 2) { error(op, 0, E_INVALID_PDU, rsp); return; }
            std::vector<Prepared> q;
            q.swap(queue_);
            queued_ = 0;
            if (p[1] == 0x01) {
                // each handle's parts in the order they came, each starting where the one before it ended
                std::vector<std::pair<uint16_t, std::string>> whole;
                for (const auto& part : q) {
                    auto it = std::find_if(whole.begin(), whole.end(), [&](const auto& w) { return w.first == part.handle; });
                    if (it == whole.end()) { whole.push_back({part.handle, ""}); it = whole.end() - 1; }
                    if (part.offset != it->second.size() || it->second.size() + part.data.size() > MAX_VALUE) {
                        error(op, part.handle, part.offset != it->second.size() ? E_INVALID_OFFSET : E_INVALID_LENGTH, rsp);
                        return;
                    }
                    it->second += part.data;
                }
                for (const auto& w : whole)
                    if (write) write(attrs_[w.first - 1].chr, w.second);
            }
            rsp->assign(1, static_cast<char>(EXECUTE_RSP));
            return;
        }
        case CONFIRM:   // (an indication's confirmation: we send none)
        case ERROR_RSP: case MTU_RSP: case FIND_INFO_RSP: case FIND_BY_TYPE_RSP: case READ_BY_TYPE_RSP: case READ_RSP:
        case READ_BLOB_RSP: case READ_GROUP_RSP: case WRITE_RSP: case PREPARE_RSP: case EXECUTE_RSP: case VALUE_NTF:
            return;   // a response or notification of the client's (to a request we never make): nothing to answer
        default:
            if (op & 0x40) return;     // a command (signed writes included): never answered
            error(op, 0, E_NOT_SUPPORTED, rsp);
            return;
    }
}

std::string GattServer::notification(int chr) {
    if (chr < 0 || static_cast<size_t>(chr) >= chars_.size() || !subscribed_[static_cast<size_t>(chr)] ||
        !(chars_[static_cast<size_t>(chr)].props & NOTIFY))
        return "";
    std::string n(1, static_cast<char>(VALUE_NTF));   // (not NOTIFY: inside the class that is the property)
    put16(&n, value_handle_[static_cast<size_t>(chr)]);
    std::string v = read ? read(chr) : std::string();
    n.append(v, 0, mtu_ - 3);
    return n;
}
