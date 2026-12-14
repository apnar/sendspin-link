// The time zone file the daemon writes for Home Assistant's zone (clock_sync.cpp tzif_from_posix): read back by the
// C library's own TZif reader (glibc here, musl on the Link: both take the POSIX footer of a version 2+ file), so
// the local times it gives are checked, not the bytes; and which zone rules are taken (tz_rule_ok)
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <string>

#include <unistd.h>

#include "clock_sync.h"

static int failed = 0;
#define CHECK(c, ...) do { if (!(c)) { std::printf("FAIL %s:%d: ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); failed++; } } while (0)

namespace {

// The local time of a UTC instant under the zone file made from rule: "HH:MM dst"
std::string local_at(const std::string& rule, time_t utc) {
    const std::string tzif = ClockSync::tzif_from_posix(rule);
    // a name of its own for each file: the C library reads the zone again only when TZ changes (a temporary name
    // that came back after a removal kept the first zone: seen in CI)
    static int n = 0;
    char path[64];
    std::snprintf(path, sizeof path, "/tmp/sl-tzif-%d-%d-XXXXXX", static_cast<int>(getpid()), ++n);
    int fd = mkstemp(path);
    if (fd < 0) return "no temp file";
    FILE* f = fdopen(fd, "wb");
    std::fwrite(tzif.data(), 1, tzif.size(), f);
    std::fclose(f);
    unsetenv("TZ");
    tzset();
    setenv("TZ", path, 1);   // (an absolute path: the file itself)
    tzset();
    tm t{};
    localtime_r(&utc, &t);
    char b[32];
    std::snprintf(b, sizeof b, "%02d:%02d %s", t.tm_hour, t.tm_min, t.tm_isdst > 0 ? "dst" : "std");
    std::remove(path);
    return b;
}

}  // namespace

int main() {
    const time_t jan = 1768478400;   // 2026-01-15 12:00 UTC
    const time_t jul = 1782907200;   // 2026-07-01 12:00 UTC
    std::string s;
    s = local_at("CST6CDT,M3.2.0,M11.1.0", jan);
    CHECK(s == "06:00 std", "Chicago in January: %s", s.c_str());
    s = local_at("CST6CDT,M3.2.0,M11.1.0", jul);
    CHECK(s == "07:00 dst", "Chicago in July: %s", s.c_str());
    s = local_at("CET-1CEST,M3.5.0,M10.5.0/3", jan);
    CHECK(s == "13:00 std", "Berlin in January: %s", s.c_str());
    s = local_at("CET-1CEST,M3.5.0,M10.5.0/3", jul);
    CHECK(s == "14:00 dst", "Berlin in July: %s", s.c_str());
    s = local_at("<+0530>-5:30", jan);
    CHECK(s == "17:30 std", "India (a quoted name, half an hour): %s", s.c_str());
    s = local_at("UTC0", jul);
    CHECK(s == "12:00 std", "UTC: %s", s.c_str());
    // the turn itself: 2026-03-08 08:00 UTC is 02:00 CST, when CDT begins (03:00)
    s = local_at("CST6CDT,M3.2.0,M11.1.0", 1772956800 - 1);
    CHECK(s == "01:59 std", "a second before the change: %s", s.c_str());
    s = local_at("CST6CDT,M3.2.0,M11.1.0", 1772956800);
    CHECK(s == "03:00 dst", "at the change: %s", s.c_str());

    CHECK(ClockSync::tz_rule_ok("CST6CDT,M3.2.0,M11.1.0"), "a usual rule taken");
    CHECK(ClockSync::tz_rule_ok("<+0530>-5:30"), "a quoted name taken");
    CHECK(!ClockSync::tz_rule_ok(""), "empty refused");
    CHECK(!ClockSync::tz_rule_ok("../../etc/passwd"), "a path refused");
    CHECK(!ClockSync::tz_rule_ok(std::string("EST5\nEDT")), "a newline refused");

    if (failed) std::printf("%d failed\n", failed);
    else std::printf("clock_test: all passed\n");
    return failed ? 1 : 0;
}
