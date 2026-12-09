// sendspin-link: _sendspin._tcp announced through Android's own mDNS daemon.
//
// The Echo Link's firmware has no avahi-daemon (its init.mt8167.rc names one that is not there), but has
// Android's mdnsd (/system/etc/init/mdnsd.rc, started on demand: "setprop ctl.start mdnsd") and its client
// library, libmdnssd.so, loaded at run time (the NDK has neither).  Music Assistant finds the player by the
// service and connects to it (server-initiated).  A thread keeps the registration and registers again after
// mdnsd goes away.
#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <thread>

class MdnsAndroid {
public:
    MdnsAndroid(std::string name, uint16_t port, std::string path) : name_(std::move(name)), port_(port), path_(std::move(path)) {}
    ~MdnsAndroid();
    MdnsAndroid(const MdnsAndroid&) = delete;
    MdnsAndroid& operator=(const MdnsAndroid&) = delete;

    bool start();      // false: libmdnssd.so is not there

private:
    void run();

    std::string name_;
    uint16_t port_;
    std::string path_;
    void* lib_ = nullptr;
    std::thread thread_;
    std::atomic<bool> run_{false};
};
