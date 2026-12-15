// sendspin-link: the network, through link-net (Linux on the Link: linux/overlay/usr/local/bin/link-net), for the
// settings page and a phone's setup.  Changes are tried and confirmed (docs/settings.md); one change at a time: the
// page's save, confirm and test, and a phone's whole setup (which holds it for its test, trial and confirmation, a
// minute or two).  Off the Link (enabled false) nothing runs and the answers say so
#pragma once

#include <atomic>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "settings.h"

class NetControl {
public:
    NetControl(bool enabled, std::string netconf, std::string mdns_host, unsigned web_port)
        : enabled_(enabled), netconf_(std::move(netconf)), mdns_host_(std::move(mdns_host)), web_port_(web_port) {}
    ~NetControl() {
        if (reader_.joinable()) reader_.join();
    }
    NetControl(const NetControl&) = delete;
    NetControl& operator=(const NetControl&) = delete;

    bool enabled() const { return enabled_; }
    // The host name announced (network.conf's, read at start): before the other threads run
    void set_host(const std::string& h) { mdns_host_ = h; }
    NetworkSettings load() const;                       // network.conf, its defaults where it has none

    // The settings page (each returns its JSON answer)
    std::string save(const std::map<std::string, std::string>& form);   // a trial, confirmed within 90 s
    std::string confirm();
    std::string scan_json();
    std::string test_json(const std::map<std::string, std::string>& form);
    std::string settings_json() const;                  // the network part of /api/settings
    long pending_s() const;                             // seconds left of a trial, 0: none
    std::vector<std::string> host_names() const;        // names the page may be opened by

    // A phone's network (Improv): tested where it can be, tried, confirmed once it has an address, else taken back.
    // *url: the settings page's address on it; *why: what failed
    bool join(const std::string& ssid, const std::string& pass, std::string* url, std::string* why);
    struct ScanLine { int signal, freq; std::string security, ssid; };
    std::vector<ScanLine> scan();

    // The 10 s hold: DHCP and automatic, a trial dropped
    void reset();
    // The setup access point (link-net ap start / stop, in the background: its log in /run/link-net.log).  name:
    // letters, digits, spaces and dashes (the caller's)
    void ap(bool on, const std::string& name = "");

    // Main loop: the interface in use, and on Wi-Fi its signal and security (link-net status, at most every 5 s, on a
    // thread of its own: the main loop never waits for it)
    void poll();
    const std::string& iface() const { return iface_; }
    int wifi_signal() const {
        std::lock_guard<std::mutex> l(wifi_mu_);
        return wifi_signal_;
    }
    std::string wifi_security() const {
        std::lock_guard<std::mutex> l(wifi_mu_);
        return wifi_security_;
    }
    // Main loop: the host name network.conf now has, when it differs from ours and no change is on trial ("": none)
    std::string hostname_changed() const;

private:
    std::string test_run(const NetworkSettings& n);     // link-net wifi-test: "ok ..." or "fail <why>"; "" no answer
    static bool on_trial();
    std::string page_url(const std::string& host) const;

    const bool enabled_;
    const std::string netconf_;
    std::string mdns_host_;
    const unsigned web_port_;
    std::string busy() const { return change_by_.load(); }
    std::mutex change_mu_;
    // who holds change_mu_, for the refusal's text: a phone's setup, a Wi-Fi test, the page's change
    std::atomic<const char*> change_by_{"another network change runs"};
    struct Holding {   // change_by_ named while the lock is held
        Holding(std::atomic<const char*>& by, const char* what) : by_(by) { by_.store(what); }
        ~Holding() { by_.store("another network change runs"); }
        Holding(const Holding&) = delete;
        Holding& operator=(const Holding&) = delete;
        std::atomic<const char*>& by_;
    };
    int64_t last_apply_ms_ = -100000;   // when the page last started a trial (link-net apply)
    std::string iface_;
    mutable std::mutex wifi_mu_;   // wifi_signal_, wifi_security_ (the reader writes them)
    std::string wifi_security_;
    int wifi_signal_ = 0;
    int64_t wifi_read_ms_ = -100000;
    std::thread reader_;
    std::atomic<bool> reading_{false};
};
