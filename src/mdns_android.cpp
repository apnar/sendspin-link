// sendspin-link: _sendspin._tcp through Android's mdnsd (mdns_android.h)
#include "mdns_android.h"

#include <arpa/inet.h>
#include <dlfcn.h>
#include <poll.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <vector>

namespace {

// dns_sd.h, as Apple's mDNSResponder (Android's mdnsd) defines it
using DNSServiceRef = struct _DNSServiceRef_t*;
using DNSServiceFlags = uint32_t;
using DNSServiceErrorType = int32_t;
using RegisterReply = void (*)(DNSServiceRef, DNSServiceFlags, DNSServiceErrorType, const char* name,
                               const char* regtype, const char* domain, void* context);
using RegisterFn = DNSServiceErrorType (*)(DNSServiceRef*, DNSServiceFlags, uint32_t ifindex, const char* name,
                                           const char* regtype, const char* domain, const char* host,
                                           uint16_t port_be, uint16_t txt_len, const void* txt, RegisterReply,
                                           void* context);
using SockFdFn = int (*)(DNSServiceRef);
using ProcessFn = DNSServiceErrorType (*)(DNSServiceRef);
using DeallocFn = void (*)(DNSServiceRef);

void on_registered(DNSServiceRef, DNSServiceFlags, DNSServiceErrorType err, const char* name, const char* regtype,
                   const char* domain, void*) {
    if (err) std::fprintf(stderr, "mdns: registration failed (%d)\n", err);
    else std::fprintf(stderr, "mdns: \"%s\" %s%s\n", name, regtype, domain);
}

}  // namespace

MdnsAndroid::~MdnsAndroid() {
    run_.store(false);
    if (thread_.joinable()) thread_.join();
    if (lib_) dlclose(lib_);
}

bool MdnsAndroid::start() {
    lib_ = dlopen("libmdnssd.so", RTLD_NOW);
    if (!lib_) { std::fprintf(stderr, "mdns: %s\n", dlerror()); return false; }
    run_.store(true);
    thread_ = std::thread([this] { run(); });
    return true;
}

void MdnsAndroid::run() {
    auto reg = reinterpret_cast<RegisterFn>(dlsym(lib_, "DNSServiceRegister"));
    auto sockfd = reinterpret_cast<SockFdFn>(dlsym(lib_, "DNSServiceRefSockFD"));
    auto process = reinterpret_cast<ProcessFn>(dlsym(lib_, "DNSServiceProcessResult"));
    auto dealloc = reinterpret_cast<DeallocFn>(dlsym(lib_, "DNSServiceRefDeallocate"));
    if (!reg || !sockfd || !process || !dealloc) { std::fprintf(stderr, "mdns: libmdnssd.so lacks the API\n"); return; }

    // TXT: one length-prefixed string, path=/sendspin
    std::string kv = "path=" + path_;
    std::vector<uint8_t> txt;
    txt.push_back(static_cast<uint8_t>(kv.size()));
    txt.insert(txt.end(), kv.begin(), kv.end());

    unsigned failures = 0;
    while (run_.load()) {
        DNSServiceRef ref = nullptr;
        DNSServiceErrorType err = reg(&ref, 0, 0, name_.c_str(), "_sendspin._tcp", nullptr, nullptr, htons(port_),
                                      static_cast<uint16_t>(txt.size()), txt.data(), on_registered, nullptr);
        if (err) {
            // mdnsd not running (yet): the boot script starts it; asked again every 5 s, said now and then
            if (++failures <= 3 || failures % 60 == 0) std::fprintf(stderr, "mdns: mdnsd not reachable (%d)\n", err);
            for (int i = 0; i < 50 && run_.load(); i++) std::this_thread::sleep_for(std::chrono::milliseconds(100));
            continue;
        }
        failures = 0;
        pollfd p = {sockfd(ref), POLLIN, 0};
        while (run_.load()) {
            int n = poll(&p, 1, 250);
            if (n < 0) break;
            if (n == 0) continue;
            if (p.revents & (POLLHUP | POLLERR) || process(ref) != 0) break;   // mdnsd went away: register again
        }
        dealloc(ref);
    }
}
