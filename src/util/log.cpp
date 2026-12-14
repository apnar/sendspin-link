// sendspin-link: the log (log.h)
#include "util/log.h"

#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <ctime>
#include <system_error>
#include <thread>

namespace sl::log {

namespace {
std::atomic<int> g_level{INFO};
// The remote syslog, under g_remote_mu: an unconnected UDP socket (-1: none) and the server's address as last
// resolved.  Unconnected (sendto), so every datagram is routed as the network is now: a connected socket keeps the
// source address of its connect(), and after a move to Wi-Fi or a new lease the kernel refuses it.  A thread per
// setting resolves the name at once and again every minute (also after a failed lookup: the network may not be up
// yet at start), until the setting changes.  Lock order: g_remote_mu, then zone_mutex (nothing logs under the latter)
std::mutex g_remote_mu;
std::condition_variable g_remote_cv;
int g_remote_fd = -1;
sockaddr_in g_remote_addr{};
bool g_remote_ok = false;
std::string g_remote_host;
unsigned g_remote_gen = 0;   // a newer set_remote() ends the older thread
time_t g_stamp_sec = 0;      // the header's time, made once a second (the zone lock not taken for every line)
char g_stamp[20] = "";

void send_remote(Level l, const char* text, size_t n) {
    std::lock_guard<std::mutex> g(g_remote_mu);
    if (g_remote_fd < 0 || !g_remote_ok) return;
    static const int SEV[] = {3, 4, 6, 7};   // err, warning, info, debug
    const time_t now = time(nullptr);
    if (now != g_stamp_sec) {
        g_stamp_sec = now;
        tm t{};
        g_stamp[0] = 0;
        std::lock_guard<std::mutex> z(zone_mutex());
        if (localtime_r(&now, &t)) strftime(g_stamp, sizeof g_stamp, "%b %e %H:%M:%S", &t);
    }
    char head[160];
    int h = std::snprintf(head, sizeof head, "<%d>%s %s sendspin-link: ", 8 + SEV[l & 3], g_stamp, g_remote_host.c_str());
    if (h <= 0) return;
    char pkt[1200];
    size_t len = std::min(static_cast<size_t>(h), sizeof pkt);
    std::memcpy(pkt, head, len);
    size_t body = std::min(n, sizeof pkt - len);
    std::memcpy(pkt + len, text, body);
    (void)!::sendto(g_remote_fd, pkt, len + body, MSG_DONTWAIT | MSG_NOSIGNAL,
                    reinterpret_cast<const sockaddr*>(&g_remote_addr), sizeof g_remote_addr);
}

// The server's name to an address, again every minute while the setting stays (gen)
void resolver(const std::string& target, unsigned gen) {   // (its own copy: std::thread copies the arguments)
    std::string name = target, port = "514";
    if (size_t c = target.rfind(':'); c != std::string::npos) {
        name = target.substr(0, c);
        port = target.substr(c + 1);
    }
    bool said_ok = false, said_fail = false;
    for (;;) {
        addrinfo hints{};
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_DGRAM;
        addrinfo* res = nullptr;
        const bool found = getaddrinfo(name.c_str(), port.c_str(), &hints, &res) == 0 && res &&
                           res->ai_addrlen == sizeof(sockaddr_in);
        sockaddr_in a{};
        if (found) std::memcpy(&a, res->ai_addr, sizeof a);
        if (res) freeaddrinfo(res);
        {
            std::unique_lock<std::mutex> g(g_remote_mu);
            if (gen != g_remote_gen) return;
            if (found) {
                g_remote_addr = a;
                g_remote_ok = true;
            }
        }
        // (logged outside the lock: a log line sends)
        if (found && !said_ok) write(INFO, "log", "also to the syslog server %s", target.c_str());
        if (!found && !said_fail) write(WARN, "log", "syslog server %s not found (tried again every minute)", target.c_str());
        said_ok = said_ok || found;
        said_fail = said_fail || !found;
        std::unique_lock<std::mutex> g(g_remote_mu);
        g_remote_cv.wait_for(g, std::chrono::minutes(1), [gen] { return gen != g_remote_gen; });
        if (gen != g_remote_gen) return;
    }
}
}  // namespace

void set_remote(const std::string& target, const std::string& host) {
    unsigned gen;
    {
        std::lock_guard<std::mutex> g(g_remote_mu);
        gen = ++g_remote_gen;
        if (g_remote_fd >= 0) ::close(g_remote_fd);
        g_remote_fd = -1;
        g_remote_ok = false;
        g_remote_host = host.empty() ? "-" : host;
        if (!target.empty()) g_remote_fd = ::socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    }
    g_remote_cv.notify_all();   // the older setting's thread ends
    if (target.empty()) return;
    std::thread(resolver, target, gen).detach();
}

void set_level(Level l) { g_level.store(l); }
bool enabled(Level l) { return l <= g_level.load(); }

namespace {
void vwrite(Level l, const char* tag, const char* fmt, va_list ap) {
    char line[1024];
    size_t n = 0;
    timespec ts{};
    clock_gettime(CLOCK_REALTIME, &ts);
    tm t{};
    // a wall clock before 2025 is the one the Link starts with, not the time: seconds since boot instead
    bool local;
    {
        std::lock_guard<std::mutex> l(zone_mutex());
        local = ts.tv_sec > 1735689600 && localtime_r(&ts.tv_sec, &t);
    }
    if (local) {
        n = strftime(line, sizeof line, "%m-%d %H:%M:%S", &t);
        n += static_cast<size_t>(std::snprintf(line + n, sizeof line - n, ".%03ld ", ts.tv_nsec / 1000000));
    } else {
        clock_gettime(CLOCK_MONOTONIC, &ts);
        n = static_cast<size_t>(std::snprintf(line, sizeof line, "+%lld.%03ld ", static_cast<long long>(ts.tv_sec),
                                              ts.tv_nsec / 1000000));
    }
    static const char L[] = "EWID";
    const size_t level_at = n;   // where the level starts: the remote copy begins there (the server stamps the time)
    n += static_cast<size_t>(std::snprintf(line + n, sizeof line - n, "%c %s: ", L[l & 3], tag));
    if (n > sizeof line - 1) n = sizeof line - 1;   // (a prefix that filled the line: room for the end)
    // (clang-tidy 18's analyzer takes a va_list parameter for uninitialized; write() starts it.  Not so from 21 on)
    const int m = std::vsnprintf(line + n, sizeof line - n, fmt, ap);   // NOLINT(clang-analyzer-valist.Uninitialized)
    if (m > 0) n += static_cast<size_t>(m);
    if (n > sizeof line - 2) n = sizeof line - 2;   // cut long lines, keep the newline
    line[n++] = '\n';
    // the remote copy: the line from the level on, without its newline
    if (level_at < n - 1) send_remote(l, line + level_at, n - 1 - level_at);
    // one write: lines from several threads never interleave
    for (size_t off = 0; off < n;) {
        ssize_t w = ::write(2, line + off, n - off);
        if (w <= 0) {
            if (w < 0 && errno == EINTR) continue;
            break;
        }
        off += static_cast<size_t>(w);
    }
}

}  // namespace

void write(Level l, const char* tag, const char* fmt, ...) {
    if (!enabled(l)) return;
    va_list ap;
    va_start(ap, fmt);
    vwrite(l, tag, fmt, ap);
    va_end(ap);
}

std::mutex& zone_mutex() {
    static std::mutex m;
    return m;
}

std::string err(int e) { return std::generic_category().message(e); }
std::string err() { return err(errno); }

}  // namespace sl::log
