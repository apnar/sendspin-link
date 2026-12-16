// sendspin-link: the Bluetooth controller, through Linux's management socket (HCI_CHANNEL_CONTROL): no BlueZ daemon.
// Two users share it:
//   - SETUP, the phone setup over Bluetooth LE (improv.cpp through ble_peripheral.h): wanted only while the Link
//     offers it;
//   - AUDIO, Bluetooth audio from a phone (bt_audio.h): classic Bluetooth (BR/EDR), wanted while the setting is on.
// The radio is powered while either wants it, configured for both: the unit's own public address from Amazon's
// factory data (the chip's own is a placeholder; kernel patch 7003 keeps a set one across power-ups), LE on (a
// static random address of the unit's own from the Ethernet MAC, used while classic is off), classic only for AUDIO (connectable, Secure Simple Pairing with
// no input or output: "just works", the device class of a loudspeaker, the name, the profiles' UUIDs, the paired
// phones' link keys); bondable and discoverable only in a pairing window.  It shares its antenna with Wi-Fi.
//
// Threads: one of its own reads the socket: answers to commands (cmd() waits for its own, any thread, one at a
// time) and events, handed to the hooks on that thread (they must not call cmd(), which would wait on that same
// thread: send() is for them).
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

class BtRadio {
public:
    enum User : unsigned { SETUP = 1, AUDIO = 2 };

    // A BR/EDR link key, as the management interface carries it
    struct LinkKey {
        uint8_t addr[6] = {};   // least significant byte first
        uint8_t type = 0;       // BDADDR_BREDR
        uint8_t key_type = 0;
        uint8_t val[16] = {};
        uint8_t pin_len = 0;
    };

    struct Hooks {
        std::function<void(const LinkKey&, bool store)> new_link_key;            // a phone paired
        std::function<void(const uint8_t addr[6], const std::string& name)> connected;   // a classic link up
        std::function<void(const uint8_t addr[6])> disconnected;
        std::function<void(const uint8_t addr[6], uint8_t status)> auth_failed;
        std::function<bool(const uint8_t addr[6])> confirm;   // pairing asks for a yes (kernel left it to us)
    };

    BtRadio() = default;
    ~BtRadio();
    BtRadio(const BtRadio&) = delete;
    BtRadio& operator=(const BtRadio&) = delete;

    void set_hooks(Hooks h);                       // before the first want()

    // User u wants the radio (or no longer): powered and configured for the users there are; false: no controller,
    // or it would not come up
    bool want(User u, bool on);
    // AUDIO's configuration, applied at the next configure (want(AUDIO), or reconfigure())
    void set_audio(const std::string& name, std::vector<LinkKey> keys);
    bool reconfigure();                            // configured again with what is set now (powered: briefly off)
    // A pairing window: bondable, and discoverable for seconds (0: closed again)
    bool set_pairable(int seconds);
    bool unpair(const uint8_t addr[6]);
    bool disconnect(const uint8_t addr[6], uint8_t type);

    // One management command to controller 0 and its answer: true for success (*reply: its parameters)
    bool cmd(uint16_t op, const void* param, size_t n, std::string* reply = nullptr);
    // One command whose answer nobody waits for (the hooks' replies to the kernel)
    void send(uint16_t op, const void* param, size_t n);

    bool powered() const { return powered_.load(); }
    unsigned users() const { return users_.load(); }
    // The radio on and answering while wanted; false: gone or hung (the next want() brings it up again)
    bool healthy();
    // At start: a radio a daemon before this one left on (it crashed, or was killed) switched off
    void off_if_left_on();

private:
    bool open_mgmt();
    bool registered();                             // controller 0 in the kernel's index list (its setup done)
    bool configure();                              // cfg_mu_ held
    void own_address();                            // cfg_mu_ held, powered off: the factory address, once
    void reader();
    void dispatch(uint16_t ev, const uint8_t* p, size_t n);

    Hooks hooks_;
    std::mutex cfg_mu_;                            // want, configure, the audio settings
    std::string name_ = "Echo Link";
    std::vector<LinkKey> keys_;
    std::atomic<unsigned> users_{0};
    std::atomic<bool> powered_{false};
    bool bredr_ = false;                           // classic on as configured
    std::atomic<bool> address_done_{false};        // own_address() settled (set, already so, or none to set);
                                                   // cleared when the controller is lost (a new one: the chip's)

    std::mutex cmd_mu_;                            // one command at a time
    std::mutex wr_mu_;                             // writes to the socket
    std::mutex rsp_mu_;
    std::condition_variable rsp_cv_;
    uint16_t want_op_ = 0;                         // the command waiting for its answer (rsp_mu_)
    uint16_t want_index_ = 0;                      // ... and its controller (0, or 0xffff: none)
    bool got_ = false;
    uint8_t status_ = 0;
    std::string reply_;

    std::atomic<int> fd_{-1};
    int wake_fd_ = -1;
    std::thread thread_;
    std::atomic<bool> run_{false};
};
