// sendspin-link: the settings page, a small HTTP/1.0 server of its own (one thread, one connection at a time,
// Connection: close).  The page (web_page.h) is one HTML file with its script inline; it talks to:
//
//   GET  /api/status            live state, JSON
//   GET  /api/settings          the settings (the password only as set or not), the network's, what this build has
//   GET  /api/log               the daemon's log, its last 64 kB
//   POST /api/settings          form-encoded KEY=value pairs; applied at once, saved, JSON result
//   POST /api/network           the same for the network: applied, reverted unless confirmed (link-net)
//   POST /api/network/confirm
//   POST /api/restart | /api/reboot
//   POST /api/esphome/forget    forget Home Assistant's key (esphome_api.h)
//   POST /api/wifi/scan         Wi-Fi networks in range (link-net scan)
//   POST /api/wifi/test         wifi_ssid, wifi_password, wifi_open: join beside the active interface, say how it went
//   POST /api/setup/join        wifi_ssid, wifi_password: the setup access point's join (a job, or a press first)
//   GET  /api/backup[?secrets=1] the settings as a file (backup.h); the passwords only when asked and the page has one
//   POST /api/restore           backup (the file's text), network (on: also the network settings, on trial)
//   POST /api/update/check | /api/update/install | /api/update/rollback   (updater.h)
//   POST /api/update/upload     the body is a new player binary (application/octet-stream, up to 32 MB): staged
//   POST /api/factory-reset     confirm=erase: everything back to the defaults at the next start (sendspin-link-run)
//
// Every POST needs the header "X-Sendspin-Link: 1": a page elsewhere cannot send that to this one without a CORS
// preflight, which this server never grants, so another site open in a browser on the LAN cannot change
// settings.  Every request with a Host header must name this device (an IP address, localhost, the host name or
// <host name>.local): a page that rebinds its own DNS name to the Link's address is same-origin and could send the
// header, but its requests still carry its own name.  A request has 5 s in all to arrive.  With a password set (web_password), every request needs HTTP Basic authentication (any user name).
// Plain HTTP on the LAN: the password keeps out casual hands, not someone reading the network.
#pragma once

#include "util/waker.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <thread>
#include <chrono>
#include <vector>

class WebUi {
public:
    struct Handlers {
        std::function<std::string()> status_json;
        std::function<std::string()> settings_json;
        std::function<std::string()> log_text;
        // form fields -> JSON result {"ok":..,"errors":..,...}
        std::function<std::string(const std::map<std::string, std::string>&)> save_settings;
        std::function<std::string(const std::map<std::string, std::string>&)> save_network;
        std::function<std::string()> confirm_network;
        std::function<std::string()> restart;
        std::function<std::string()> reboot;
        std::function<std::string()> forget_ha;   // Home Assistant's key forgotten: it adopts the device again
        // action=volume (volume=0..100), mute, unmute, play, pause, next, previous: as the knob and the button do
        std::function<std::string(const std::map<std::string, std::string>&)> control;
        std::function<std::string()> test_tone;   // left, right, then 50 Hz for the sub, while nothing plays
        std::function<std::string()> wifi_scan;   // Wi-Fi networks in range, JSON
        std::function<std::string(const std::map<std::string, std::string>&)> wifi_test;   // a test join, JSON
        std::function<std::string(const std::map<std::string, std::string>&)> setup_join;  // the access point's join
        std::function<std::string(bool secrets)> backup;   // the backup file's text
        std::function<std::string()> diagnostics;          // a text file for a bug report (no secrets)
        std::function<std::string(const std::map<std::string, std::string>&)> factory_reset;   // confirm=erase
        std::function<std::string(const std::map<std::string, std::string>&)> restore;
        std::function<std::string()> update_check, update_install, update_rollback;
        std::function<std::string(const std::string& file)> update_stage;   // after an upload into update_upload_path
        std::string update_upload_path;           // empty: no uploads
        std::function<std::string()> password;   // empty: none
        std::function<std::vector<std::string>()> host_names;   // names the Host header may carry (besides IPs, localhost)
    };

    WebUi(uint16_t port, Handlers h) : port_(port), h_(std::move(h)) {}
    ~WebUi();
    WebUi(const WebUi&) = delete;
    WebUi& operator=(const WebUi&) = delete;

    bool start();
    void serve_fd(int fd) { serve(fd, "fuzz", ""); }   // one request on a connected socket, as run() does (fuzz harness)
    static constexpr const char* SETUP_AP = "192.168.73.1";   // the setup access point's address (link-net ap)
    // (tests: SL_TEST_SETUP_AP names another local address that the server treats as the access point's)
    std::string setup_ap_ = SETUP_AP;

private:
    void run();
    void serve(int fd, const std::string& peer, const std::string& local);
    void upload(int fd, size_t len, const std::string& start);
    bool host_ok(const std::string& host_hdr) const;

    uint16_t port_;
    Handlers h_;
    int listen_fd_ = -1;
    std::thread thread_;
    std::atomic<bool> run_{false};
    sl::Waker wake_;                 // the stop
    // The password lockout, per client address (an IPv6 one by its /64): its distinct wrong passwords of the last
    // 5 minutes (a hash of each: a stale tab repeating an old password counts once) and the time it is refused until
    // after five.  Another address (the owner's) is not locked out by someone else's guesses.  At most 64 addresses
    // kept, and then one shared count ("*") for the rest
    struct Guard {
        std::vector<std::pair<std::chrono::steady_clock::time_point, size_t>> fails;
        std::chrono::steady_clock::time_point locked_until{};
    };
    std::map<std::string, Guard> guards_;
};
