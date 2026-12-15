// sendspin-link: a minimal mDNS responder (RFC 6762/6763), for Linux on the Echo Link.
//
// Alpine on the Link has no avahi (it would bring D-Bus and package scripts with it), and the device needs only a
// handful of records per service: PTR <type>.local -> "<instance>.<type>.local", its SRV (port, <host>.local) and
// TXT, the host's A record, and the DNS-SD enumeration PTRs.  Two services: _sendspin._tcp (Music Assistant dials the
// player) and _esphomelib._tcp (Home Assistant finds the device; esphome_api.h).  Answers queries for them (multicast,
// or unicast to the asker for a QU question or one from another port than 5353), announces at start, whenever the
// address changes and when a TXT record changes, says goodbye (TTL 0) at the end.  No probing: the names are the
// owner's to keep unique (the host name's default carries the MAC's last three bytes); another device's answer that
// claims one of them is noted (conflict()), for the page.  One thread; IPv4 transport (AAAA records answered).
#pragma once

#include "util/waker.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

class MdnsResponder {
public:
    struct Service {
        std::string instance;           // "Echo Link"
        std::string type;               // "_sendspin._tcp"
        uint16_t port = 0;
        std::vector<std::string> txt;   // "key=value" strings
    };

    explicit MdnsResponder(std::string host) : host_(std::move(host)) {}
    // The Sendspin service alone (the original interface)
    MdnsResponder(std::string instance, std::string host, uint16_t port, const std::string& path) : host_(std::move(host)) {
        add({std::move(instance), "_sendspin._tcp", port, {"path=" + path}});
    }
    ~MdnsResponder();
    MdnsResponder(const MdnsResponder&) = delete;
    MdnsResponder& operator=(const MdnsResponder&) = delete;

    int add(Service s);                                       // before or after start; returns its index
    void set_txt(int index, std::vector<std::string> txt);    // announced again
    // A goodbye for one service, silence about it for WITHDRAW_S, then announced again: what a reboot looks like to a
    // browser.  Music Assistant redials a player it lost without a goodbye only on a new mDNS service (app.cpp, announce_cycle)
    void cycle(int index);
    static constexpr int WITHDRAW_S = 15;
    bool start();

    // The answer to one received packet (empty: none), and whether it goes back to the sender only.  The run thread's,
    // public for the fuzz harness; set_address_for_test gives it the address it answers with.
    std::vector<uint8_t> reply(const uint8_t* buf, size_t n, bool from_mdns_port, bool* unicast);
    void set_address_for_test(uint32_t addr) { addr_ = addr; }
    void set_address6_for_test(std::vector<std::array<uint8_t, 16>> a) { addrs6_ = std::move(a); }
    // An announcement of service svc (under mu_ in the run thread; tests call it directly)
    std::vector<uint8_t> announce_packet(int svc, uint32_t ttl);
    // Another device claiming our host name or a service instance name, seen in the last 10 minutes ("" for none)
    std::string conflict() const;

private:
    // K_NSEC: the host's types (A, and AAAA when it has IPv6 addresses); K_AAAA: svc is the index in addrs6_
    enum Kind { K_PTR, K_SRV, K_TXT, K_A, K_ENUM, K_NSEC, K_AAAA };
    struct Rec { Kind kind; int svc; bool operator==(const Rec& o) const { return kind == o.kind && svc == o.svc; } };
    void run();
    // question: the query's question section as it came (a legacy unicast reply repeats it, RFC 6762 6.7)
    std::vector<uint8_t> packet(const std::vector<Rec>& answers, const std::vector<Rec>& additional, uint32_t ttl,
                                uint16_t id = 0, const std::vector<uint8_t>& question = {}, uint16_t qdcount = 0);
    void send(const std::vector<uint8_t>& p, const void* to, unsigned tolen);
    void announce(uint32_t ttl);
    void check_conflict(const uint8_t* buf, size_t n, const std::string& host);   // under mu_

    std::string host_;
    std::mutex mu_;                 // services_
    std::vector<Service> services_;
    std::atomic<bool> reannounce_{false};
    std::atomic<int> cycle_req_{-1};
    int withdrawn_ = -1;            // run thread only: the service not announced nor answered for, -1 for none
    uint32_t addr_ = 0;             // our IPv4 (network order), 0 while none
    // Our IPv6 addresses on the same interface (netinfo.h ipv6_addrs; run thread only).  Announced and answered over
    // IPv4 mDNS: the records say where the host is, whichever transport carries them
    std::vector<std::array<uint8_t, 16>> addrs6_;
    void host_recs(std::vector<Rec>& v) const;   // the A and the AAAAs
    unsigned ifindex_ = 0;          // the interface it is on
    long carrier_changes_ = -1;     // its count of carrier changes: a cable moved with the address kept re-announces
    int fd_ = -1;
    std::thread thread_;
    std::atomic<bool> run_{false};
    sl::Waker wake_;                 // a stop, or a request for the thread (add, set_txt, cycle)
    mutable std::mutex conflict_mu_;
    std::string conflict_;
    int64_t conflict_ms_ = 0;
};
