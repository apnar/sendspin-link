// The Bluetooth controller: see bt_radio.h
#include "bt_radio.h"

#include "util/clock.h"
#include "util/fs.h"
#include "util/log.h"
#include "util/netinfo.h"
#include "util/proc.h"

#ifdef __linux__

#include <poll.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstring>
#include <utility>

namespace {

// <bluetooth/bluetooth.h>, <bluetooth/hci.h> and <bluetooth/mgmt.h>, which the toolchain lacks
constexpr int AF_BT = 31, BTPROTO_HCI = 1;
constexpr unsigned short HCI_DEV_NONE = 0xffff, HCI_CHANNEL_CONTROL = 3;
struct sockaddr_hci { sa_family_t family; unsigned short dev, channel; };
enum : uint16_t {
    OP_READ_INDEX_LIST = 0x0003, OP_READ_INFO = 0x0004, OP_SET_POWERED = 0x0005, OP_SET_DISCOVERABLE = 0x0006, OP_SET_CONNECTABLE = 0x0007,
    OP_SET_BONDABLE = 0x0009, OP_SET_SSP = 0x000b, OP_SET_LE = 0x000d, OP_SET_DEV_CLASS = 0x000e,
    OP_SET_LOCAL_NAME = 0x000f, OP_ADD_UUID = 0x0010, OP_REMOVE_UUID = 0x0011, OP_LOAD_LINK_KEYS = 0x0012,
    OP_DISCONNECT = 0x0014, OP_PIN_CODE_REPLY = 0x0016, OP_PIN_CODE_NEG_REPLY = 0x0017, OP_SET_IO_CAPABILITY = 0x0018,
    OP_UNPAIR_DEVICE = 0x001b, OP_USER_CONFIRM_REPLY = 0x001c, OP_USER_CONFIRM_NEG_REPLY = 0x001d,
    OP_USER_PASSKEY_NEG_REPLY = 0x001f, OP_SET_BREDR = 0x002a, OP_SET_STATIC_ADDRESS = 0x002b,
    OP_SET_PUBLIC_ADDRESS = 0x0039, OP_REMOVE_ADVERTISING = 0x003f,
    EV_CMD_COMPLETE = 0x0001, EV_CMD_STATUS = 0x0002, EV_NEW_LINK_KEY = 0x0009, EV_DEVICE_CONNECTED = 0x000b,
    EV_DEVICE_DISCONNECTED = 0x000c, EV_PIN_CODE_REQUEST = 0x000e, EV_USER_CONFIRM_REQUEST = 0x000f,
    EV_USER_PASSKEY_REQUEST = 0x0010, EV_AUTH_FAILED = 0x0011,
};
constexpr uint8_t BDADDR_BREDR = 0;

uint16_t le16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | p[1] << 8); }

// The unit's own static random address: its MAC's bytes (the Link's Ethernet MAC, an Echo Sub's IDME Wi-Fi MAC), the
// two top bits set (Core Vol 6 Part B 1.3.2.1)
bool static_address(uint8_t a[6]) {
    uint8_t m[6];
    if (!sl::net::unit_mac(m)) return false;
    for (int i = 0; i < 5; i++) a[i] = m[5 - i];   // least significant octet first
    a[5] = static_cast<uint8_t>(0xc0 | (m[0] & 0x3f));
    return true;
}

bool have_controller() { return access("/sys/class/bluetooth/hci0", F_OK) == 0; }

// The unit's own Bluetooth address from Amazon's factory data (lk puts the IDME field bt_mac_addr in the device
// tree: 12 hex digits, most significant first), least significant byte first; false when there is none
bool factory_address(uint8_t a[6]) {
    std::string v;
    if (!sl::fs::read_all("/proc/device-tree/idme/bt_mac_addr/value", &v, 64)) return false;
    std::string hex;
    for (char c : v)
        if (std::isxdigit(static_cast<unsigned char>(c))) hex += c;
        else if (c != '\0' && c != '\n') return false;
    if (hex.size() != 12) return false;
    bool zero = true, ones = true;
    for (int i = 0; i < 6; i++) {
        auto nib = [](char c) { return c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10; };
        a[5 - i] = static_cast<uint8_t>(nib(hex[2 * i]) << 4 | nib(hex[2 * i + 1]));
        zero = zero && a[5 - i] == 0;
        ones = ones && a[5 - i] == 0xff;
    }
    return !zero && !ones;
}

// link-bt up (proc.h: a session of its own, none of our descriptors)
bool link_bt_up() { return sl::proc::run({"/usr/local/bin/link-bt", "up"}) == 0; }

// A 16-bit UUID as the management interface takes 128-bit ones: the Bluetooth base UUID, least significant byte first
void uuid128_le(uint16_t u, uint8_t out[16]) {
    static constexpr uint8_t BASE_LE[16] = {0xfb, 0x34, 0x9b, 0x5f, 0x80, 0x00, 0x00, 0x80,
                                            0x00, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    std::memcpy(out, BASE_LE, 16);
    out[12] = static_cast<uint8_t>(u & 0xff);
    out[13] = static_cast<uint8_t>(u >> 8);
}

// The name in a device's extended inquiry response data (complete, else shortened)
std::string eir_name(const uint8_t* p, size_t n) {
    std::string shortened;
    while (n >= 2 && p[0] && p[0] <= n - 1) {
        const uint8_t len = p[0], type = p[1];
        if (type == 0x09) return {reinterpret_cast<const char*>(p + 2), static_cast<size_t>(len - 1)};
        if (type == 0x08) shortened.assign(reinterpret_cast<const char*>(p + 2), static_cast<size_t>(len - 1));
        p += 1 + len;
        n -= 1 + len;
    }
    return shortened;
}

}  // namespace

BtRadio::~BtRadio() {
    if (run_.exchange(false)) {
        uint64_t one = 1;
        if (::write(wake_fd_, &one, sizeof one) < 0) {}
        thread_.join();
    }
    for (int fd : {fd_.load(), wake_fd_})
        if (fd >= 0) ::close(fd);
}

void BtRadio::set_hooks(Hooks h) { hooks_ = std::move(h); }

bool BtRadio::open_mgmt() {
    if (fd_.load() >= 0) return true;
    const int fd = ::socket(AF_BT, SOCK_RAW | SOCK_CLOEXEC, BTPROTO_HCI);
    sockaddr_hci a{AF_BT, HCI_DEV_NONE, HCI_CHANNEL_CONTROL};
    if (fd < 0 || ::bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof a) < 0) {
        LOGW("bluetooth", "no management socket (%s)", sl::log::err().c_str());
        if (fd >= 0) ::close(fd);
        return false;
    }
    fd_.store(fd);
    wake_fd_ = ::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    run_.store(true);
    thread_ = std::thread([this] { reader(); });
    return true;
}

void BtRadio::send(uint16_t op, const void* param, size_t n) {
    const int fd = fd_.load();
    if (fd < 0 || n > 0xffff) return;
    std::vector<uint8_t> buf(6 + n);   // (Load Link Keys: 3 + 25 a phone)
    buf[0] = static_cast<uint8_t>(op);
    buf[1] = static_cast<uint8_t>(op >> 8);
    // controller 0; the index list is asked of none
    buf[2] = buf[3] = op == OP_READ_INDEX_LIST ? 0xff : 0;
    buf[4] = static_cast<uint8_t>(n);
    buf[5] = static_cast<uint8_t>(n >> 8);
    if (n) std::memcpy(buf.data() + 6, param, n);
    std::lock_guard<std::mutex> l(wr_mu_);
    if (::write(fd, buf.data(), buf.size()) != static_cast<ssize_t>(buf.size())) LOGW("bluetooth", "command 0x%04x not sent", op);
}

bool BtRadio::cmd(uint16_t op, const void* param, size_t n, std::string* reply) {
    if (fd_.load() < 0) return false;
    std::lock_guard<std::mutex> one(cmd_mu_);
    {
        std::lock_guard<std::mutex> l(rsp_mu_);
        want_op_ = op;
        want_index_ = op == OP_READ_INDEX_LIST ? 0xffff : 0;
        got_ = false;
    }
    send(op, param, n);
    std::unique_lock<std::mutex> l(rsp_mu_);
    const bool answered = rsp_cv_.wait_for(l, std::chrono::seconds(3), [this] { return got_; });
    want_op_ = 0;
    if (!answered) {
        LOGW("bluetooth", "no answer to command 0x%04x", op);
        return false;
    }
    if (status_) LOGW("bluetooth", "command 0x%04x refused (status 0x%02x)", op, status_);
    if (reply) *reply = reply_;
    return status_ == 0;
}

void BtRadio::reader() {
    uint8_t buf[1024];
    const int fd = fd_.load();   // (set before this thread starts, closed after it ends)
    if (fd < 0) return;
    while (run_.load()) {
        pollfd p[2] = {{fd, POLLIN, 0}, {wake_fd_, POLLIN, 0}};
        if (poll(p, 2, 1000) <= 0 || (p[1].revents & POLLIN)) continue;
        const ssize_t r = ::recv(fd, buf, sizeof buf, MSG_DONTWAIT);
        if (r < 6) continue;
        const uint16_t ev = le16(buf), index = le16(buf + 2), len = le16(buf + 4);
        if (6 + static_cast<size_t>(len) > static_cast<size_t>(r)) continue;
        const uint8_t* q = buf + 6;
        if (ev == EV_CMD_COMPLETE || ev == EV_CMD_STATUS) {
            if (len < 3) continue;
            std::lock_guard<std::mutex> l(rsp_mu_);
            // (a status of 0 in CMD_STATUS is "pending": the completion follows)
            if (le16(q) != want_op_ || index != want_index_ || got_ || (ev == EV_CMD_STATUS && q[2] == 0)) continue;
            got_ = true;
            status_ = q[2];
            reply_.assign(reinterpret_cast<const char*>(q + 3), ev == EV_CMD_COMPLETE ? len - 3u : 0u);
            rsp_cv_.notify_all();
            continue;
        }
        if (index == 0) dispatch(ev, q, len);
    }
}

void BtRadio::dispatch(uint16_t ev, const uint8_t* p, size_t n) {
    switch (ev) {
        case EV_NEW_LINK_KEY:
            if (n >= 26 && hooks_.new_link_key) {
                LinkKey k;
                std::memcpy(k.addr, p + 1, 6);
                k.type = p[7];
                k.key_type = p[8];
                std::memcpy(k.val, p + 9, 16);
                k.pin_len = p[25];
                hooks_.new_link_key(k, p[0] != 0);
            }
            break;
        case EV_DEVICE_CONNECTED:
            if (n >= 13 && p[6] == BDADDR_BREDR && hooks_.connected) {
                const size_t eir = std::min<size_t>(le16(p + 11), n - 13);
                hooks_.connected(p, eir_name(p + 13, eir));
            }
            break;
        case EV_DEVICE_DISCONNECTED:
            if (n >= 7 && p[6] == BDADDR_BREDR && hooks_.disconnected) hooks_.disconnected(p);
            break;
        case EV_AUTH_FAILED:
            if (n >= 8 && hooks_.auth_failed) hooks_.auth_failed(p, p[7]);
            break;
        case EV_USER_CONFIRM_REQUEST:
            // (with no input or output on our side the kernel answers "just works" itself, and asks only when a key
            // for the address exists already: so the hook is no gate for a new device; BtAudio's list is)
            if (n >= 7) send(hooks_.confirm && hooks_.confirm(p) ? OP_USER_CONFIRM_REPLY : OP_USER_CONFIRM_NEG_REPLY, p, 7);
            break;
        case EV_USER_PASSKEY_REQUEST:
            if (n >= 7) send(OP_USER_PASSKEY_NEG_REPLY, p, 7);   // (nothing to type a passkey on)
            break;
        case EV_PIN_CODE_REQUEST:
            // legacy pairing (devices from before Bluetooth 2.1): "0000", in a pairing window
            if (n >= 7) {
                if (hooks_.confirm && hooks_.confirm(p)) {
                    uint8_t r[7 + 1 + 16] = {};
                    std::memcpy(r, p, 7);
                    r[7] = 4;
                    for (int i = 0; i < 4; i++) r[8 + i] = '0';
                    send(OP_PIN_CODE_REPLY, r, sizeof r);
                } else {
                    send(OP_PIN_CODE_NEG_REPLY, p, 7);
                }
            }
            break;
        default:
            break;
    }
}

// cfg_mu_ held, the controller off: its public address set to the unit's own from the factory data, once a daemon
// (the kernel keeps it, and with patch 7003 programs it again at every power-up).  Setting it takes the controller
// away for a moment (the kernel programs it and lets it go again): waited for
void BtRadio::own_address() {
    if (address_done_) return;
    uint8_t want[6];
    if (!factory_address(want)) {
        address_done_ = true;
        LOGI("bluetooth", "no address in the factory data: the chip's own kept");
        return;
    }
    std::string info;
    if (!cmd(OP_READ_INFO, nullptr, 0, &info) || info.size() < 6) return;   // (tried again at the next configure)
    if (std::memcmp(info.data(), want, 6) == 0) {
        address_done_ = true;
        return;
    }
    // Really off first.  For 2 s after its setup the kernel keeps a controller up to switch it off by itself
    // ("auto off"): Set Powered off does nothing then, and an address set in that window takes it away for good (the
    // kernel's power-up takes a shortcut that never lists it again: seen on the Link, 2026-12-15).  On, then off,
    // ends that window.  Both answered, and the controller then reads as off, or the address waits for the next
    // configure (set in that window it would cost the controller until a reboot)
    const uint8_t on = 1, off = 0;
    if (!cmd(OP_SET_POWERED, &on, 1) || !cmd(OP_SET_POWERED, &off, 1) || !cmd(OP_READ_INFO, nullptr, 0, &info) ||
        info.size() < 17 || (static_cast<uint8_t>(info[13]) & 1)) {
        LOGW("bluetooth", "the controller did not settle off: its own address at the next configure");
        return;
    }
    if (!cmd(OP_SET_PUBLIC_ADDRESS, want, 6)) {
        address_done_ = true;   // (refused: a kernel or driver that cannot; not asked again)
        LOGW("bluetooth", "the factory address was not taken: the chip's own kept");
        return;
    }
    for (int i = 0; i < 20; i++) {
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        if (cmd(OP_READ_INFO, nullptr, 0, &info) && info.size() >= 6) break;
    }
    cmd(OP_SET_POWERED, &off, 1);
    address_done_ = true;
    LOGI("bluetooth", "the unit's own address (from the factory data) set%s",
         info.size() >= 6 && std::memcmp(info.data(), want, 6) == 0 ? "" : ", not yet read back");
}

// cfg_mu_ held: powered off; the unit's own address; LE on; classic as the users need it; then on
bool BtRadio::configure() {
    const uint8_t off = 0, on = 1, nio = 3;
    const bool audio = users_.load() & AUDIO;
    cmd(OP_SET_POWERED, &off, 1);
    own_address();
    // not on the chip's placeholder address while the unit's own is still to be set (tried again: want())
    if (!address_done_.load()) return false;
    if (!cmd(OP_SET_LE, &on, 1)) return false;
    if (audio) {
        if (!cmd(OP_SET_BREDR, &on, 1)) return false;
        cmd(OP_SET_SSP, &on, 1);
        if (!cmd(OP_SET_CONNECTABLE, &on, 1)) return false;
        if (!cmd(OP_SET_BONDABLE, &off, 1)) return false;
        cmd(OP_SET_IO_CAPABILITY, &nio, 1);
        // the name (248 bytes and a NUL), then the short name (10 and a NUL)
        char nm[249 + 11] = {};
        name_.copy(nm, 248);
        name_.copy(nm + 249, 10);
        cmd(OP_SET_LOCAL_NAME, nm, sizeof nm);
        const uint8_t cls[2] = {0x04, 0x14};                // audio/video: loudspeaker
        cmd(OP_SET_DEV_CLASS, cls, 2);
        uint8_t u[17] = {};
        cmd(OP_REMOVE_UUID, u, 16);                          // (all zero: every UUID)
        // the profiles, for the inquiry response; Audio Sink with the service classes rendering and audio
        for (const auto& [uuid, hint] : {std::pair<uint16_t, uint8_t>{0x110b, 0x24}, {0x110c, 0x00}, {0x110e, 0x00}}) {
            uuid128_le(uuid, u);
            u[16] = hint;
            cmd(OP_ADD_UUID, u, 17);
        }
        std::vector<uint8_t> lk(3 + 25 * keys_.size());
        lk[1] = static_cast<uint8_t>(keys_.size());
        lk[2] = static_cast<uint8_t>(keys_.size() >> 8);
        for (size_t i = 0; i < keys_.size(); i++) {
            uint8_t* k = lk.data() + 3 + 25 * i;
            std::memcpy(k, keys_[i].addr, 6);
            k[6] = BDADDR_BREDR;
            k[7] = keys_[i].key_type;
            std::memcpy(k + 8, keys_[i].val, 16);
            k[24] = keys_[i].pin_len;
        }
        cmd(OP_LOAD_LINK_KEYS, lk.data(), lk.size());
    } else {
        cmd(OP_SET_BREDR, &off, 1);
        cmd(OP_SET_BONDABLE, &off, 1);
        cmd(OP_SET_IO_CAPABILITY, &nio, 1);
    }
    if (uint8_t a[6]; static_address(a)) cmd(OP_SET_STATIC_ADDRESS, a, 6);
    if (!cmd(OP_SET_POWERED, &on, 1)) return false;
    bredr_ = audio;
    return true;
}

// Read Index List: a count, then the indexes (16 bits each).  A controller appears there only once its setup (the
// firmware, the first power-up) is done; commands sent to it before then are refused, and a burst of them during
// that setup left it never listed at all (seen on the Link, 2026-12-15)
bool BtRadio::registered() {
    std::string r;
    if (!cmd(OP_READ_INDEX_LIST, nullptr, 0, &r) || r.size() < 2) return false;
    const size_t n = static_cast<uint8_t>(r[0]) | static_cast<uint8_t>(r[1]) << 8;
    for (size_t i = 0; i < n && 2 + 2 * i + 1 < r.size(); i++)
        if (r[2 + 2 * i] == 0 && r[3 + 2 * i] == 0) return true;
    return false;
}

bool BtRadio::want(User u, bool on) {
    std::lock_guard<std::mutex> l(cfg_mu_);
    const unsigned next = on ? (users_.load() | u) : (users_.load() & ~static_cast<unsigned>(u));
    users_.store(next);
    if (!next) {
        if (powered_.exchange(false)) {
            const uint8_t off = 0, inst = 1;
            send(OP_REMOVE_ADVERTISING, &inst, 1);   // (whether there was any: no answer awaited)
            cmd(OP_SET_POWERED, &off, 1);
            LOGI("bluetooth", "off");
        }
        bredr_ = false;
        return true;
    }
    // the driver, the first time (the modules stay: the kernel cannot unload them)
    if (!have_controller()) address_done_.store(false);   // (the driver loads it anew: the chip's address)
    if (!have_controller() && !link_bt_up()) {
        LOGW("bluetooth", "no controller (link-bt up failed)");
        users_.store(next & ~static_cast<unsigned>(u));
        return false;
    }
    if (!open_mgmt()) {
        users_.store(next & ~static_cast<unsigned>(u));
        return false;
    }
    if (powered_.load() && bredr_ == static_cast<bool>(next & AUDIO)) return true;
    // nothing to the controller until its setup is done (up to 15 s after the driver loads)
    bool listed = false;
    for (int i = 0; i < 75 && !(listed = registered()); i++) std::this_thread::sleep_for(std::chrono::milliseconds(200));
    if (!listed) {
        LOGW("bluetooth", "the controller never finished its setup");
        users_.store(next & ~static_cast<unsigned>(u));
        return false;
    }
    // the controller registers a moment after the driver's setup: a few tries
    bool ok = false;
    for (int i = 0; i < 10 && !(ok = configure()); i++) std::this_thread::sleep_for(std::chrono::milliseconds(500));
    powered_.store(ok);
    if (!ok) {
        LOGW("bluetooth", "the controller would not power on");
        users_.store(next & ~static_cast<unsigned>(u));
        return false;
    }
    LOGI("bluetooth", "on (%s)", (next & AUDIO) ? (next & SETUP ? "audio and the setup" : "audio") : "the setup");
    return true;
}

void BtRadio::set_audio(const std::string& name, std::vector<LinkKey> keys) {
    std::lock_guard<std::mutex> l(cfg_mu_);
    name_ = name;
    keys_ = std::move(keys);
}

bool BtRadio::reconfigure() {
    std::lock_guard<std::mutex> l(cfg_mu_);
    if (!users_.load() || fd_.load() < 0) return true;
    const bool ok = configure();
    powered_.store(ok);
    return ok;
}

bool BtRadio::set_pairable(int seconds) {
    std::lock_guard<std::mutex> l(cfg_mu_);
    if (!powered_.load() || !bredr_) return false;
    const uint8_t on = seconds > 0 ? 1 : 0;
    // discoverable (general) with the kernel's own timeout, and bondable while it lasts (closed by the caller)
    const uint8_t d[3] = {on, static_cast<uint8_t>(seconds & 0xff), static_cast<uint8_t>((seconds >> 8) & 0xff)};
    const uint8_t off = 0;
    if (on && !cmd(OP_SET_BONDABLE, &on, 1)) {
        cmd(OP_SET_BONDABLE, &off, 1);   // (unanswered is not untaken)
        return false;
    }
    const bool ok = cmd(OP_SET_DISCOVERABLE, d, 3);
    // closing, or the window did not open: bondable off (never left on with nothing to close it); a close that is
    // not answered is tried once more
    if ((!on || !ok) && !cmd(OP_SET_BONDABLE, &off, 1) && !cmd(OP_SET_BONDABLE, &off, 1))
        LOGW("bluetooth", "bondable could not be switched off");
    return ok;
}

bool BtRadio::unpair(const uint8_t addr[6]) {
    uint8_t p[8] = {};
    std::memcpy(p, addr, 6);
    p[6] = BDADDR_BREDR;
    p[7] = 1;                                              // and disconnect it
    return cmd(OP_UNPAIR_DEVICE, p, sizeof p);
}

bool BtRadio::disconnect(const uint8_t addr[6], uint8_t type) {
    uint8_t p[7];
    std::memcpy(p, addr, 6);
    p[6] = type;
    return cmd(OP_DISCONNECT, p, sizeof p);
}

bool BtRadio::healthy() {
    if (!users_.load() || !powered_.load()) return true;   // (off: nothing to ask)
    std::string info;
    // Read Controller Info: address 6, version 1, manufacturer 2, supported settings 4, current settings 4 (bit 0
    // powered).  No controller, no answer, or off behind our back
    const bool ok = have_controller() && cmd(OP_READ_INFO, nullptr, 0, &info) && info.size() >= 17 &&
                    (static_cast<uint8_t>(info[13]) & 1);
    if (!ok) {
        powered_.store(false);                             // want() configures it from the start
        address_done_.store(false);                        // (a controller that comes back has the chip's address)
        LOGW("bluetooth", "the controller %s", have_controller() ? "stopped answering" : "is gone");
    }
    return ok;
}

void BtRadio::off_if_left_on() {
    if (!have_controller()) return;
    std::lock_guard<std::mutex> l(cfg_mu_);
    if (!open_mgmt() || !registered()) return;   // (in its setup: nothing left on to switch off)
    std::string info;
    if (!cmd(OP_READ_INFO, nullptr, 0, &info) || info.size() < 17 || !(static_cast<uint8_t>(info[13]) & 1)) return;
    const uint8_t inst = 1, off = 0;
    send(OP_REMOVE_ADVERTISING, &inst, 1);
    if (cmd(OP_SET_POWERED, &off, 1)) LOGI("bluetooth", "off (a daemon before this one left it on)");
}

#endif
