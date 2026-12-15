// Bluetooth LE peripheral: see ble_peripheral.h
#include "ble_peripheral.h"

#include "util/clock.h"
#include "util/log.h"

#ifdef __linux__

#include <fcntl.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cstring>

namespace {

// <bluetooth/bluetooth.h> and <bluetooth/l2cap.h>, which the toolchain lacks
constexpr int AF_BT = 31, BTPROTO_L2CAP = 0, SOL_BT = 274, BT_SECURITY = 4;
constexpr unsigned short ATT_CID = 4;
constexpr uint8_t BDADDR_LE_PUBLIC = 1, BDADDR_LE_RANDOM = 2;
struct sockaddr_l2 { sa_family_t family; unsigned short psm; uint8_t bdaddr[6]; unsigned short cid; uint8_t bdaddr_type; };
struct bt_security { uint8_t level, key_size; };
enum : uint16_t { OP_DISCONNECT = 0x0014, OP_ADD_ADVERTISING = 0x003e, OP_REMOVE_ADVERTISING = 0x003f };
constexpr uint32_t ADV_CONNECTABLE = 1u << 0;

bool have_controller() { return access("/sys/class/bluetooth/hci0", F_OK) == 0; }

}  // namespace

BlePeripheral::~BlePeripheral() {
    if (run_.exchange(false)) {
        uint64_t one = 1;
        if (::write(wake_fd_, &one, sizeof one) < 0) {}
        thread_.join();
    }
    for (int fd : {listen_fd_[0], listen_fd_[1], wake_fd_, conn_fd_})
        if (fd >= 0) ::close(fd);
}

bool BlePeripheral::up() {
    std::lock_guard<std::mutex> l(up_mu_);
    if (powered_.load() && radio_.powered()) return true;
    if (!radio_.want(BtRadio::SETUP, true)) return false;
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
                LOGW("bluetooth", "no ATT socket (%s)", sl::log::err().c_str());
                if (fd >= 0) ::close(fd);
                fd = -1;
            }
            listen_fd_[i] = fd;
        }
        if (listen_fd_[0] < 0 && listen_fd_[1] < 0) {
            radio_.want(BtRadio::SETUP, false);   // nothing to serve a phone with: not left on for it
            return false;
        }
        wake_fd_ = ::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
        run_.store(true);
        thread_ = std::thread([this] { run(); });
    }
    powered_.store(true);
    return true;
}

void BlePeripheral::down() {
    drop();
    std::lock_guard<std::mutex> l(up_mu_);
    if (!powered_.exchange(false)) return;
    const uint8_t inst = 1;
    radio_.send(OP_REMOVE_ADVERTISING, &inst, 1);   // (no answer awaited: refused when advertise("") went first)
    radio_.want(BtRadio::SETUP, false);
}

bool BlePeripheral::healthy() {
    if (!powered_.load()) return true;   // (off: nothing to ask)
    if (radio_.healthy() && radio_.powered()) return true;
    powered_.store(false);               // up() brings it back from the start
    return false;
}

bool BlePeripheral::advertise(const std::string& adv, const std::string& rsp) {
    if (!powered_.load()) return true;
    uint8_t inst = 1;
    bool ok;
    if (adv.empty()) ok = radio_.cmd(OP_REMOVE_ADVERTISING, &inst, 1);
    else if (adv.size() > 31 || rsp.size() > 31) return true;
    else {
        uint8_t p[11 + 62] = {};
        p[0] = inst;
        p[1] = static_cast<uint8_t>(ADV_CONNECTABLE);     // flags (32 bits), duration and timeout: none (0)
        p[9] = static_cast<uint8_t>(adv.size());
        p[10] = static_cast<uint8_t>(rsp.size());
        std::copy(adv.begin(), adv.end(), p + 11);                // (binary: advertising data)
        std::copy(rsp.begin(), rsp.end(), p + 11 + adv.size());
        ok = radio_.cmd(OP_ADD_ADVERTISING, p, 11 + adv.size() + rsp.size());
    }
    // a refusal is the controller's answer; with no controller left the radio is down, for up() to bring back
    if (!ok && !have_controller()) {
        powered_.store(false);
        LOGW("bluetooth", "the controller is gone");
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
    radio_.cmd(OP_DISCONNECT, peer, sizeof peer);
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
                LOGI("bluetooth", "the phone asks for an MTU of %u", buf[1] | buf[2] << 8);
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
                        LOGI("bluetooth", "characteristic %d changed, the phone has not subscribed to it", c);
                    unsubscribed_told |= 1u << c;
                    continue;
                }
                if (n.size() >= gatt_.mtu()) LOGI("bluetooth", "a notification cut at the MTU (%u)", gatt_.mtu());
                if (::write(conn, n.data(), n.size()) < 0) LOGW("bluetooth", "a notification failed (%s)", sl::log::err().c_str());
            }
        }
    }
}

#endif
