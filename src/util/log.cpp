// sendspin-link: the log (log.h)
#include "util/log.h"

#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <ctime>
#include <system_error>

namespace sl::log {

namespace {
std::atomic<int> g_level{INFO};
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
    n += static_cast<size_t>(std::snprintf(line + n, sizeof line - n, "%c %s: ", L[l & 3], tag));
    if (n > sizeof line - 1) n = sizeof line - 1;   // (a prefix that filled the line: room for the end)
    // (clang-tidy 18's analyzer takes a va_list parameter for uninitialized; write() starts it.  Not so from 21 on)
    const int m = std::vsnprintf(line + n, sizeof line - n, fmt, ap);   // NOLINT(clang-analyzer-valist.Uninitialized)
    if (m > 0) n += static_cast<size_t>(m);
    if (n > sizeof line - 2) n = sizeof line - 2;   // cut long lines, keep the newline
    line[n++] = '\n';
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
