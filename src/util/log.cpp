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
#include <mutex>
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
// One line out: its time (real, else since boot), the level, the part, the text
void emit(Level l, const char* tag, timespec ts, timespec mono, const char* msg) {
    char line[1024];
    size_t n = 0;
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
        n = static_cast<size_t>(std::snprintf(line, sizeof line, "+%lld.%03ld ", static_cast<long long>(mono.tv_sec),
                                              mono.tv_nsec / 1000000));
    }
    static const char L[] = "EWID";
    const size_t level_at = n;   // where the level starts: the remote copy begins there (the server stamps the time)
    n += static_cast<size_t>(std::snprintf(line + n, sizeof line - n, "%c %s: ", L[l & 3], tag));
    if (n > sizeof line - 1) n = sizeof line - 1;   // (a prefix that filled the line: room for the end)
    const int m = std::snprintf(line + n, sizeof line - n, "%s", msg);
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

// The deferred lines of real-time threads: a fixed ring, taken under a lock held only to copy
struct Deferred {
    Level l;
    char tag[24];      // (copied: a caller's tag may be a string that is gone by the flush)
    timespec real, mono;
    char text[240];
};
constexpr size_t DEFER_N = 32;
std::mutex g_defer_mu;
Deferred g_defer[DEFER_N];
size_t g_defer_head = 0, g_defer_count = 0;
unsigned g_defer_dropped = 0;
std::atomic<unsigned> g_defer_missed{0};   // lines not even buffered: the flusher held the lock
std::atomic<bool> g_defer_any{false};
thread_local bool t_deferred = false;

}  // namespace

void defer_this_thread() { t_deferred = true; }

void flush_deferred() {
    if (!g_defer_any.load(std::memory_order_relaxed)) return;
    Deferred out[DEFER_N];
    size_t n;
    unsigned dropped;
    {
        std::lock_guard<std::mutex> g(g_defer_mu);
        n = g_defer_count;
        for (size_t i = 0; i < n; i++) out[i] = g_defer[(g_defer_head + i) % DEFER_N];
        g_defer_head = (g_defer_head + n) % DEFER_N;
        g_defer_count = 0;
        dropped = g_defer_dropped + g_defer_missed.exchange(0);
        g_defer_dropped = 0;
        g_defer_any.store(false);
    }
    for (size_t i = 0; i < n; i++) emit(out[i].l, out[i].tag, out[i].real, out[i].mono, out[i].text);
    if (dropped) {
        timespec r{}, m{};
        clock_gettime(CLOCK_REALTIME, &r);
        clock_gettime(CLOCK_MONOTONIC, &m);
        char t[96];
        std::snprintf(t, sizeof t, "%u lines of the audio threads dropped (too many at once)", dropped);
        emit(WARN, "log", r, m, t);
    }
}

void write(Level l, const char* tag, const char* fmt, ...) {
    if (!enabled(l)) return;
    timespec real{}, mono{};
    clock_gettime(CLOCK_REALTIME, &real);
    clock_gettime(CLOCK_MONOTONIC, &mono);
    va_list ap;
    va_start(ap, fmt);
    if (t_deferred) {
        // (never waits: when the flusher holds the lock, the line counts as dropped)
        std::unique_lock<std::mutex> g(g_defer_mu, std::try_to_lock);
        if (g.owns_lock() && g_defer_count < DEFER_N) {
            Deferred& d = g_defer[(g_defer_head + g_defer_count) % DEFER_N];
            d.l = l;
            std::snprintf(d.tag, sizeof d.tag, "%s", tag);
            d.real = real;
            d.mono = mono;
            std::vsnprintf(d.text, sizeof d.text, fmt, ap);   // NOLINT(clang-analyzer-valist.Uninitialized)
            g_defer_count++;
        } else if (g.owns_lock()) {
            g_defer_dropped++;
        } else {
            g_defer_missed.fetch_add(1);
        }
        g_defer_any.store(true);
        va_end(ap);
        return;
    }
    char msg[1024];
    std::vsnprintf(msg, sizeof msg, fmt, ap);   // NOLINT(clang-analyzer-valist.Uninitialized)
    va_end(ap);
    flush_deferred();   // (the audio threads' lines first: they came before this one)
    emit(l, tag, real, mono, msg);
}

std::mutex& zone_mutex() {
    static std::mutex m;
    return m;
}

std::string err(int e) { return std::generic_category().message(e); }
std::string err() { return err(errno); }

}  // namespace sl::log
