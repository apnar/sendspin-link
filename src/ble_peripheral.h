// Bluetooth LE peripheral on Linux's own stack, for setting the Link up from a phone (improv.cpp): no BlueZ daemon.
//   - the controller through the management socket (HCI_CHANNEL_CONTROL): powered, LE only, not bondable, a static
//     random address of the unit's own (from the Ethernet MAC: the EEPROM's public address may be every unit's),
//     and one connectable advertising instance whose data the caller gives;
//   - the phone's link through an L2CAP socket on the ATT channel (CID 4), one at a time, served by a GattServer.
// up() loads the driver the first time (link-bt), down() switches the radio off again: it shares its antenna with
// Wi-Fi, and is wanted only while the Link offers its setup.
//
// Threads: one of its own reads the link and answers it (the GattServer and its callbacks run there).  up(),
// down(), advertise(), drop() talk to the kernel directly and may be called from any thread (one at a time:
// mgmt_mu_); notify() only marks the characteristic, for the link's thread to send.
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

#include "gatt_server.h"

class BleIface {
public:
    virtual ~BleIface() = default;
    virtual bool up() = 0;                          // the radio on, configured; false: no Bluetooth here
    virtual void down() = 0;                        // advertising stopped, any link ended, the radio off
    // adv empty: none.  false only when the controller is gone (it must be brought up again), not for a refusal
    virtual bool advertise(const std::string& adv, const std::string& rsp) = 0;
    virtual void notify(int chr) = 0;
    virtual void drop() = 0;                        // end the link that is up, if any
    // The radio on and answering (a cheap question to the controller); false: gone or hung, to be brought up again
    virtual bool healthy() { return true; }
};

#ifdef __linux__
class BlePeripheral : public BleIface {
public:
    explicit BlePeripheral(GattServer& gatt) : gatt_(gatt) {}
    ~BlePeripheral() override;

    // Called on the link's thread: a phone connected (true) or its link ended; anything at all came from it
    std::function<void(bool up)> on_connection;
    std::function<void()> on_heard;

    bool up() override;
    void down() override;
    bool advertise(const std::string& adv, const std::string& rsp) override;
    // At start: a radio a daemon before this one left on (it crashed, or was killed) switched off; nothing loaded
    void off_if_left_on();
    void notify(int chr) override;
    void drop() override;
    bool healthy() override;

private:
    bool mgmt(uint16_t op, const void* param, size_t n, std::string* reply = nullptr);
    bool configure();
    bool open_mgmt();
    void run();
    void close_link();

    GattServer& gatt_;
    std::mutex mgmt_mu_;
    int mgmt_fd_ = -1;
    int listen_fd_[2] = {-1, -1};        // ATT on the public and on the random address
    int wake_fd_ = -1;                   // an eventfd: notify() and stop
    std::thread thread_;
    std::atomic<bool> run_{false};
    std::atomic<bool> powered_{false};
    std::atomic<uint32_t> pending_{0};   // characteristics to notify (bit per index)
    std::atomic<int64_t> drop_gen_{-1};  // the link drop() ended (only that one is closed, not one after it)
    // the link (the thread's own, but its address is read by drop() under link_mu_); link_gen_ counts the links, so
    // a link that came after the one drop() meant is told apart even with the same descriptor number
    std::mutex link_mu_;
    int conn_fd_ = -1;
    int64_t link_gen_ = 0;
    uint8_t peer_[7] = {};               // address, then its type (BDADDR_LE_*)
};
#endif
