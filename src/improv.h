// Setting the Link up from a phone: Improv Wi-Fi over Bluetooth LE (https://www.improv-wifi.com/ble/), which the
// Home Assistant app and Home Assistant's improv_ble integration speak.  A Link without a network advertises; a
// phone connects, may scan for networks, sends a network's name and password, and gets the settings page's address
// once the Link is on that network.  Home Assistant then finds it by mDNS as an ESPHome device.
//
// The rules are echo-dot-assist's (hassmic's improv.c, MIT; its header gives the reasons at length), here in short:
//   - not set up (Home Assistant has not adopted the Link and the settings page has no password) and no network for
//     OFFLINE_OOBE s: advertised, open to any phone;
//   - set up and no network for OFFLINE_LOST s: advertised, but a network switch or scan needs a press of the action
//     button while a phone is connected and the ring shows that it waits; the press is good for AUTH_SECS and one
//     switch; a failed switch renews it, PRESS_FAILS times at most and within PRESS_SECS of the press;
//   - on a network (again): "provisioned" for PROVISIONED_SECS after a switch, a phone let go after ONLINE_SECS on
//     the network, then the radio is switched off;
//   - a set-up Link's link without authorization ends after WAIT_SECS with nothing from the phone, and after
//     LINK_SECS in any case (a phone that keeps talking cannot keep it); identify at most once in IDENT_SECS for it;
//   - a failed switch gives a phone another ONLINE_SECS on a network (to try again), but HELD_SECS on one in all.
// Set up: Home Assistant adopted the Link, the settings page has a password, or the Link has been on a network
// before (app_setup.cpp keeps that mark): only a Link that never had a network is open to any phone.
// The press cannot tell whose phone waits: docs/setup-from-a-phone.md says to press only when your own app asks.
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "ble_peripheral.h"
#include "gatt_server.h"

struct WifiNet {
    std::string ssid;
    int signal = 0;          // dBm
    bool secured = true;
};

struct ImprovHooks {
    std::function<bool()> enabled;           // the setting (improv=on)
    std::function<bool()> online;            // an IPv4 address on Ethernet or Wi-Fi with a carrier
    std::function<bool()> set_up;            // adopted by Home Assistant, a settings page password, or ever online
    std::string name;                        // the Link's name, as Home Assistant shows it (fixed while running)
    // Blocking: networks in range, strongest first; false when none could be had
    std::function<bool(std::vector<WifiNet>*)> scan;
    // Blocking: join the network, save it once that worked; true with *url (the settings page), else *why
    std::function<bool(const std::string& ssid, const std::string& pass, std::string* url, std::string* why)> join;
    std::string version;
    std::string model = "Echo Link";         // the device's model (board.h), in the device information
};

class Improv {
public:
    explicit Improv(ImprovHooks h);
    ~Improv();

    GattServer& gatt() { return gatt_; }
    // The link's callbacks (BlePeripheral::on_connection, on_heard) and its radio: then start()
    void on_connection(bool up);
    void on_heard();
    void start(BleIface* ble);
    void stop();                             // the radio off; before the BleIface goes

    // A short press of the action button: true if a phone waited for it (the press is taken), else false
    bool authorize();
    // For the ring: 0 nothing, 1 offering the setup, 2 a phone waits for the button
    int ring() const { return ring_.load(); }
    // Events for the main loop, each taken once: an identify asked for, an authorization given
    bool take_identify() { return identify_.exchange(false); }
    bool take_authorized() { return authorized_.exchange(false); }
    std::string status();                    // for the settings page: what it is doing

    // Tests: "<oobe> <lost> <auth> <provisioned> <online> <wait> <ident> [<link> <held>]" seconds
    void set_times(const std::string& t);

    // A packet's strings (command, length, strings, checksum); -1 if they do not fill it exactly (and the fuzzer's)
    static int parse_strings(const std::string& p, std::vector<std::string>* out, int max);

private:
    enum { ST_AUTH_REQUIRED = 1, ST_AUTHORIZED, ST_PROVISIONING, ST_PROVISIONED };
    enum { M_OFF, M_OOBE, M_LOST };
    enum { A_NONE, A_JOIN, A_SCAN, A_IDENTIFY };
    struct Ask { int kind = A_NONE; bool paid = false; std::string ssid, pass; };

    std::string on_read(int chr);
    void on_write(int chr, const std::string& v);
    void worker();
    bool may(int64_t now);
    void show(int64_t now);
    bool stale();
    void advertise();
    void end_link();
    void set_state(int s);
    void set_error(int e);
    void set_result(int cmd, const std::vector<std::string>& strings);
    void command(const std::string& p, int64_t now, Ask* a);
    void answer_scan(const std::vector<WifiNet>& nets);

    ImprovHooks h_;
    GattServer gatt_;
    BleIface* ble_ = nullptr;
    std::thread thread_;
    std::atomic<bool> run_{false};
    std::atomic<int> ring_{0};
    std::atomic<bool> identify_{false}, authorized_{false};
    std::atomic<int> status_{0};

    std::mutex mu_;
    std::condition_variable cv_;
    int mode_ = M_OFF, st_ = ST_AUTH_REQUIRED, err_ = 0;
    bool connected_ = false, ended_ = false, provisioned_ = false, waits_ = false, joining_ = false, scanning_ = false;
    bool radio_ = false;
    int64_t auth_until_ = 0, provisioned_at_ = 0, wait_since_ = 0, heard_at_ = 0, settle_until_ = 0, ident_at_ = 0;
    int64_t on_ms_ = 0, held_on_ms_ = 0, radio_retry_ = 0, connected_at_ = 0, rx_at_ms_ = 0;
    int64_t press_at_ = 0, radio_check_ = 0;
    int press_fails_ = 0;
    std::string rx_, cmd_, result_;
    std::vector<std::string> last_scan_;
    int last_adv_st_ = 0;

    int OFFLINE_OOBE = 20, OFFLINE_LOST = 600, AUTH_SECS = 60, PROVISIONED_SECS = 60, ONLINE_SECS = 60,
        WAIT_SECS = 120, IDENT_SECS = 60, LINK_SECS = 600, HELD_SECS = 300;
    static constexpr int PRESS_FAILS = 3, PRESS_SECS = 300, RADIO_CHECK_SECS = 30;
};
