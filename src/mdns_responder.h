// sendspin-link: a minimal mDNS responder (RFC 6762/6763) for _sendspin._tcp, for Linux on the Echo Link.
//
// Alpine on the Link has no avahi (it would bring D-Bus and package scripts with it), and the service needs only
// a handful of records: PTR _sendspin._tcp.local -> "<name>._sendspin._tcp.local", its SRV (port, <host>.local)
// and TXT (path=/sendspin), the host's A record, and the DNS-SD enumeration PTR.  Answers queries for them
// (multicast, or unicast to the asker for a QU question or one from another port than 5353), announces at start
// and whenever the address changes, says goodbye (TTL 0) at the end.  No probing: the names are the owner's to
// keep unique.  One thread; IPv4 only.
#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>

class MdnsResponder {
public:
    MdnsResponder(std::string instance, std::string host, uint16_t port, std::string path)
        : instance_(std::move(instance)), host_(std::move(host)), port_(port), path_(std::move(path)) {}
    ~MdnsResponder();
    MdnsResponder(const MdnsResponder&) = delete;
    MdnsResponder& operator=(const MdnsResponder&) = delete;

    bool start();

private:
    enum Rec : unsigned { R_PTR = 1, R_SRV = 2, R_TXT = 4, R_A = 8, R_ENUM = 16 };
    void run();
    std::vector<uint8_t> packet(unsigned answers, unsigned additional, uint32_t ttl, uint16_t id = 0) const;
    void send(const std::vector<uint8_t>& p, const void* to, unsigned tolen);
    void announce(uint32_t ttl);

    std::string instance_, host_;
    uint16_t port_;
    std::string path_;
    uint32_t addr_ = 0;          // our IPv4 (network order), 0 while none
    int fd_ = -1;
    std::thread thread_;
    std::atomic<bool> run_{false};
};
