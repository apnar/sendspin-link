// Bluetooth LE peripheral: see ble_peripheral.h
#include "ble_peripheral.h"

#ifdef __linux__

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

// <bluetooth/bluetooth.h>, <bluetooth/hci.h>, <bluetooth/l2cap.h> and <bluetooth/mgmt.h>, which the toolchain lacks
constexpr int AF_BT = 31, BTPROTO_L2CAP = 0, BTPROTO_HCI = 1, SOL_BT = 274, BT_SECURITY = 4;
constexpr unsigned short HCI_DEV_NONE = 0xffff, HCI_CHANNEL_CONTROL = 3, ATT_CID = 4;
constexpr uint8_t BDADDR_LE_PUBLIC = 1, BDADDR_LE_RANDOM = 2;
struct sockaddr_hci { sa_family_t family; unsigned short dev, channel; };
struct sockaddr_l2 { sa_family_t family; unsigned short psm; uint8_t bdaddr[6]; unsigned short cid; uint8_t bdaddr_type; };
struct bt_security { uint8_t level, key_size; };
enum : uint16_t {
    OP_READ_INFO = 0x0004, OP_SET_POWERED = 0x0005, OP_SET_BONDABLE = 0x0009, OP_SET_LE = 0x000d, OP_DISCONNECT = 0x0014,
    OP_SET_IO_CAPABILITY = 0x0018, OP_SET_BREDR = 0x002a, OP_SET_STATIC_ADDRESS = 0x002b,
    OP_ADD_ADVERTISING = 0x003e, OP_REMOVE_ADVERTISING = 0x003f,
    EV_CMD_COMPLETE = 0x0001, EV_CMD_STATUS = 0x0002,
};
constexpr uint32_t ADV_CONNECTABLE = 1u << 0;

uint16_t le16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | p[1] << 8); }

int64_t now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// The unit's own static random address: the Ethernet MAC's bytes, the two top bits set (Core Vol 6 Part B 1.3.2.1)
bool static_address(uint8_t a[6]) {
    FILE* f = std::fopen("/sys/class/net/eth0/address", "r");
    if (!f) return false;
    unsigned m[6];
    bool ok = std::fscanf(f, "%x:%x:%x:%x:%x:%x", &m[0], &m[1], &m[2], &m[3], &m[4], &m[5]) == 6;
    std::fclose(f);
    if (!ok) return false;
    for (int i = 0; i < 5; i++) a[i] = static_cast<uint8_t>(m[5 - i]);   // least significant octet first
    a[5] = static_cast<uint8_t>(0xc0 | (m[0] & 0x3f));
    return true;
}

bool have_controller() { return access("/sys/class/bluetooth/hci0", F_OK) == 0; }

// link-bt up, as the daemon runs its commands: a session of its own, none of our descriptors (std::system would
// pass them on, and hold a lock of ours while the driver loads)
bool link_bt_up() {
    pid_t pid = fork();
    if (pid < 0) return false;
    if (pid == 0) {
        setsid();
        for (int fd = 3; fd < 1024; fd++) close(fd);
        signal(SIGPIPE, SIG_DFL);
        execl("/usr/local/bin/link-bt", "link-bt", "up", static_cast<char*>(nullptr));
        _exit(127);
    }
    int st = 0;
    if (waitpid(pid, &st, 0) < 0) return false;
    return WIFEXITED(st) && WEXITSTATUS(st) == 0;
}

}  // namespace

BlePeripheral::~BlePeripheral() {
    if (run_.exchange(false)) {
        uint64_t one = 1;
        if (::write(wake_fd_, &one, sizeof one) < 0) {}
        thread_.join();
    }
    for (int fd : {mgmt_fd_, listen_fd_[0], listen_fd_[1], wake_fd_, conn_fd_})
        if (fd >= 0) ::close(fd);
}

// One management command to controller 0, and its answer: true for success (*reply: its parameters)
bool BlePeripheral::mgmt(uint16_t op, const void* param, size_t n, std::string* reply) {
    if (mgmt_fd_ < 0) return false;
    uint8_t buf[512];
    buf[0] = static_cast<uint8_t>(op);
    buf[1] = static_cast<uint8_t>(op >> 8);
    buf[2] = buf[3] = 0;                                  // controller 0
    buf[4] = static_cast<uint8_t>(n);
    buf[5] = static_cast<uint8_t>(n >> 8);
    if (n > sizeof buf - 6) return false;
    if (n) std::memcpy(buf + 6, param, n);
    // what is waiting is older than this command (an answer that came after its command gave up, others' events):
    // read away, or it could pass for this one's answer
    uint8_t junk[512];
    while (::recv(mgmt_fd_, junk, sizeof junk, MSG_DONTWAIT) > 0) {}
    if (::write(mgmt_fd_, buf, 6 + n) != static_cast<ssize_t>(6 + n)) return false;
    const int64_t end = now_ms() + 3000;
    for (;;) {
        const int64_t left = end - now_ms();
        if (left <= 0) { std::fprintf(stderr, "bluetooth: no answer to command 0x%04x\n", op); return false; }
        pollfd p{mgmt_fd_, POLLIN, 0};
        if (poll(&p, 1, static_cast<int>(left)) <= 0) continue;
        ssize_t r = ::read(mgmt_fd_, buf, sizeof buf);
        if (r < 9) continue;                              // events of others (connections, settings): not ours
        const uint16_t ev = le16(buf), len = le16(buf + 4);
        if ((ev != EV_CMD_COMPLETE && ev != EV_CMD_STATUS) || le16(buf + 2) != 0 || le16(buf + 6) != op) continue;
        const uint8_t status = buf[8];
        if (reply && ev == EV_CMD_COMPLETE && len >= 3 && 6 + static_cast<ssize_t>(len) <= r)
            reply->assign(reinterpret_cast<const char*>(buf + 9), len - 3);
        if (status) std::fprintf(stderr, "bluetooth: command 0x%04x refused (status 0x%02x)\n", op, status);
        return ev == EV_CMD_COMPLETE && status == 0;
    }
}

// mgmt_mu_ held: powered off, LE only, not bondable, no input or output, our static address; then on
bool BlePeripheral::configure() {
    uint8_t off = 0, on = 1, nio = 3, a[6];
    mgmt(OP_SET_POWERED, &off, 1);
    if (!mgmt(OP_SET_LE, &on, 1)) return false;
    mgmt(OP_SET_BREDR, &off, 1);
    mgmt(OP_SET_BONDABLE, &off, 1);
    mgmt(OP_SET_IO_CAPABILITY, &nio, 1);
    if (static_address(a)) mgmt(OP_SET_STATIC_ADDRESS, a, 6);
    return mgmt(OP_SET_POWERED, &on, 1);
}

bool BlePeripheral::up() {
    if (powered_.load()) return true;
    // the driver, the first time (the modules stay: the kernel cannot unload them); not under mgmt_mu_, it takes long
    if (!have_controller() && !link_bt_up()) {
        std::fprintf(stderr, "bluetooth: no controller (link-bt up failed)\n");
        return false;
    }
    std::lock_guard<std::mutex> l(mgmt_mu_);
    if (powered_.load()) return true;
    if (!open_mgmt()) return false;
    // the controller registers a moment after the driver's setup: a few tries
    bool ok = false;
    for (int i = 0; i < 10 && !(ok = configure()); i++) std::this_thread::sleep_for(std::chrono::milliseconds(500));
    if (!ok) { std::fprintf(stderr, "bluetooth: the controller would not power on\n"); return false; }
    if (!run_.load()) {
        const uint8_t types[2] = {BDADDR_LE_PUBLIC, BDADDR_LE_RANDOM};
        for (int i = 0; i < 2; i++) {
            int fd = ::socket(AF_BT, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, BTPROTO_L2CAP);
            sockaddr_l2 sa{};
            sa.family = AF_BT;
            sa.cid = ATT_CID;
            sa.bdaddr_type = types[i];
            bt_security sec{1, 0};                        // BT_SECURITY_LOW: none
            if (fd < 0 || ::bind(fd, reinterpret_cast<sockaddr*>(&sa), sizeof sa) < 0 ||
                ::setsockopt(fd, SOL_BT, BT_SECURITY, &sec, sizeof sec) < 0 || ::listen(fd, 1) < 0) {
                std::fprintf(stderr, "bluetooth: no ATT socket (%s)\n", std::strerror(errno));
                if (fd >= 0) ::close(fd);
                fd = -1;
            }
            listen_fd_[i] = fd;
        }
        if (listen_fd_[0] < 0 && listen_fd_[1] < 0) {
            uint8_t off = 0;
            mgmt(OP_SET_POWERED, &off, 1);   // nothing to serve a phone with: not left on
            return false;
        }
        wake_fd_ = ::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
        run_.store(true);
        thread_ = std::thread([this] { run(); });
    }
    powered_.store(true);
    std::fprintf(stderr, "bluetooth: on\n");
    return true;
}

void BlePeripheral::down() {
    drop();
    std::lock_guard<std::mutex> l(mgmt_mu_);
    if (!powered_.exchange(false)) return;
    uint8_t inst = 1, off = 0;
    mgmt(OP_REMOVE_ADVERTISING, &inst, 1);
    mgmt(OP_SET_POWERED, &off, 1);
    std::fprintf(stderr, "bluetooth: off\n");
}

void BlePeripheral::off_if_left_on() {
    if (!have_controller()) return;
    std::lock_guard<std::mutex> l(mgmt_mu_);
    if (!open_mgmt()) return;
    // Read Controller Info: address 6, version 1, manufacturer 2, supported settings 4, current settings 4 (bit 0:
    // powered)
    std::string info;
    if (!mgmt(OP_READ_INFO, nullptr, 0, &info) || info.size() < 17 || !(static_cast<uint8_t>(info[13]) & 1)) return;
    uint8_t inst = 1, off = 0;
    mgmt(OP_REMOVE_ADVERTISING, &inst, 1);
    if (mgmt(OP_SET_POWERED, &off, 1)) std::fprintf(stderr, "bluetooth: off (a daemon before this one left it on)\n");
}

bool BlePeripheral::healthy() {
    std::lock_guard<std::mutex> l(mgmt_mu_);
    if (!powered_.load()) return true;   // (off: nothing to ask)
    std::string info;
    // Read Controller Info: current settings at 13, bit 0 powered.  No controller, no answer, or off behind our back
    const bool ok = have_controller() && mgmt(OP_READ_INFO, nullptr, 0, &info) && info.size() >= 17 &&
                    (static_cast<uint8_t>(info[13]) & 1);
    if (!ok) {
        powered_.store(false);           // up() configures it from the start
        std::fprintf(stderr, "bluetooth: the controller %s\n", have_controller() ? "stopped answering" : "is gone");
    }
    return ok;
}

// mgmt_mu_ held: the management socket, once
bool BlePeripheral::open_mgmt() {
    if (mgmt_fd_ >= 0) return true;
    mgmt_fd_ = ::socket(AF_BT, SOCK_RAW | SOCK_CLOEXEC, BTPROTO_HCI);
    sockaddr_hci a{AF_BT, HCI_DEV_NONE, HCI_CHANNEL_CONTROL};
    if (mgmt_fd_ < 0 || ::bind(mgmt_fd_, reinterpret_cast<sockaddr*>(&a), sizeof a) < 0) {
        std::fprintf(stderr, "bluetooth: no management socket (%s)\n", std::strerror(errno));
        if (mgmt_fd_ >= 0) ::close(mgmt_fd_);
        mgmt_fd_ = -1;
        return false;
    }
    return true;
}

bool BlePeripheral::advertise(const std::string& adv, const std::string& rsp) {
    std::lock_guard<std::mutex> l(mgmt_mu_);
    if (!powered_.load()) return true;
    uint8_t inst = 1;
    bool ok;
    if (adv.empty()) ok = mgmt(OP_REMOVE_ADVERTISING, &inst, 1);
    else if (adv.size() > 31 || rsp.size() > 31) return true;
    else {
        uint8_t p[11 + 62] = {};
        p[0] = inst;
        p[1] = static_cast<uint8_t>(ADV_CONNECTABLE);     // flags (32 bits), duration and timeout: none (0)
        p[9] = static_cast<uint8_t>(adv.size());
        p[10] = static_cast<uint8_t>(rsp.size());
        std::memcpy(p + 11, adv.data(), adv.size());
        std::memcpy(p + 11 + adv.size(), rsp.data(), rsp.size());
        ok = mgmt(OP_ADD_ADVERTISING, p, 11 + adv.size() + rsp.size());
    }
    // a refusal is the controller's answer; with no controller left the radio is down, for up() to bring back
    if (!ok && !have_controller()) {
        powered_.store(false);
        std::fprintf(stderr, "bluetooth: the controller is gone\n");
        return false;
    }
    return true;
}

void BlePeripheral::notify(int chr) {
    if (chr < 0 || chr >= 32 || wake_fd_ < 0) return;
    pending_.fetch_or(1u << chr);
    uint64_t one = 1;
    if (::write(wake_fd_, &one, sizeof one) < 0) {}
}

void BlePeripheral::drop() {
    uint8_t peer[7];
    int64_t gen;
    {
        std::lock_guard<std::mutex> l(link_mu_);
        if (conn_fd_ < 0) return;
        gen = link_gen_;
        std::memcpy(peer, peer_, sizeof peer);
    }
    // the link itself, at once (closing the channel alone leaves it to the kernel's idle timeout); and our end
    {
        std::lock_guard<std::mutex> l(mgmt_mu_);
        mgmt(OP_DISCONNECT, peer, sizeof peer);
    }
    drop_gen_.store(gen);
    uint64_t one = 1;
    if (wake_fd_ >= 0 && ::write(wake_fd_, &one, sizeof one) < 0) {}
}

void BlePeripheral::close_link() {
    bool was;
    {
        std::lock_guard<std::mutex> l(link_mu_);
        was = conn_fd_ >= 0;
        if (was) ::close(conn_fd_);
        conn_fd_ = -1;
    }
    if (was && on_connection) on_connection(false);
}

void BlePeripheral::run() {
    uint8_t buf[1024];
    std::string rsp;
    // logged once a link: a peer in range must not fill the log on userdata by repeating a request
    bool mtu_told = false;
    uint32_t unsubscribed_told = 0;
    while (run_.load()) {
        int conn;
        { std::lock_guard<std::mutex> l(link_mu_); conn = conn_fd_; }
        pollfd p[4] = {{wake_fd_, POLLIN, 0}, {listen_fd_[0], POLLIN, 0}, {listen_fd_[1], POLLIN, 0}, {conn, POLLIN, 0}};
        if (poll(p, 4, 1000) <= 0) continue;
        if (p[0].revents & POLLIN) {
            uint64_t v;
            if (::read(wake_fd_, &v, sizeof v) < 0) {}
            // the link drop() meant, if it is still the one up (a phone that came after it stays)
            if (const int64_t g = drop_gen_.exchange(-1); g >= 0) {
                bool same;
                { std::lock_guard<std::mutex> l(link_mu_); same = conn_fd_ >= 0 && link_gen_ == g; }
                if (same) close_link();
            }
        }
        for (int i = 1; i <= 2; i++) {
            if (!(p[i].revents & POLLIN)) continue;
            sockaddr_l2 sa{};
            socklen_t sl = sizeof sa;
            int fd = ::accept4(p[i].fd, reinterpret_cast<sockaddr*>(&sa), &sl, SOCK_CLOEXEC);
            if (fd < 0) continue;
            bool taken;
            {
                std::lock_guard<std::mutex> l(link_mu_);
                taken = conn_fd_ < 0;
                if (taken) {
                    conn_fd_ = fd;
                    link_gen_++;
                    std::memcpy(peer_, sa.bdaddr, 6);
                    peer_[6] = sa.bdaddr_type;
                }
            }
            if (!taken) { ::close(fd); continue; }     // one phone at a time
            gatt_.reset();
            pending_.store(0);
            mtu_told = false;
            unsubscribed_told = 0;
            if (on_connection) on_connection(true);
        }
        { std::lock_guard<std::mutex> l(link_mu_); conn = conn_fd_; }
        if (conn >= 0 && p[3].fd == conn && (p[3].revents & (POLLIN | POLLHUP | POLLERR))) {
            ssize_t n = ::read(conn, buf, sizeof buf);
            if (n <= 0) { close_link(); continue; }
            if (on_heard) on_heard();
            if (n >= 3 && buf[0] == 0x02 && !mtu_told) {
                mtu_told = true;
                std::fprintf(stderr, "bluetooth: the phone asks for an MTU of %u\n", buf[1] | buf[2] << 8);
            }
            gatt_.handle(buf, static_cast<size_t>(n), &rsp);
            if (!rsp.empty() && ::write(conn, rsp.data(), rsp.size()) < 0) {}
        }
        // notifications, lowest characteristic first (the state before the result: improv.cpp)
        if (uint32_t bits = pending_.exchange(0); bits && conn >= 0) {
            for (int c = 0; c < 32; c++) {
                if (!(bits & (1u << c))) continue;
                std::string n = gatt_.notification(c);
                if (n.empty()) {
                    if (!(unsubscribed_told & (1u << c)))
                        std::fprintf(stderr, "bluetooth: characteristic %d changed, the phone has not subscribed to it\n", c);
                    unsubscribed_told |= 1u << c;
                    continue;
                }
                if (n.size() >= gatt_.mtu()) std::fprintf(stderr, "bluetooth: a notification cut at the MTU (%u)\n", gatt_.mtu());
                if (::write(conn, n.data(), n.size()) < 0) std::fprintf(stderr, "bluetooth: a notification failed (%s)\n", std::strerror(errno));
            }
        }
    }
}

#endif
