// sendspin-link: the wall clock (clock_sync.h)
#include "clock_sync.h"

#include <unistd.h>

#include <cstdlib>
#include <ctime>

#include "util/clock.h"
#include "util/fs.h"
#include "util/log.h"
#include "util/proc.h"

namespace {
constexpr const char* TIME_HA_FLAG = "/run/time-ha";                       // link-net starts no ntpd while it exists
constexpr const char* TZ_SAVED = "/data/sendspin-link/config/localtime";        // the zone file, kept on userdata (link-boot copies it)
constexpr int64_t HA_GONE_MS = 10 * 60 * 1000;
}  // namespace

// A minimal TZif (RFC 8536) whose footer is the POSIX TZ rule: musl reads the rule from there.  One transition long
// ago to UTC, so every real time is past the table and goes by the rule
std::string ClockSync::tzif_from_posix(const std::string& posix) {
    auto u32 = [](std::string& o, uint32_t v) { for (int i = 3; i >= 0; i--) o += static_cast<char>(v >> (8 * i) & 0xff); };
    auto u64 = [](std::string& o, uint64_t v) { for (int i = 7; i >= 0; i--) o += static_cast<char>(v >> (8 * i) & 0xff); };
    auto header = [&](std::string& o) {
        o += "TZif2";
        o.append(15, '\0');
        u32(o, 0); u32(o, 0); u32(o, 0);    // isutcnt, isstdcnt, leapcnt
        u32(o, 1); u32(o, 1); u32(o, 4);    // timecnt, typecnt, charcnt
    };
    auto body = [&](std::string& o, bool wide) {
        if (wide) u64(o, static_cast<uint64_t>(INT64_C(-2147483648))); else u32(o, 0x80000000u);
        o += '\0';                          // the transition's type
        u32(o, 0); o += '\0'; o += '\0';    // ttinfo: UTC, not DST, name at 0
        o.append("UTC", 4);
    };
    std::string o;
    header(o); body(o, false);
    header(o); body(o, true);
    o += "\n" + posix + "\n";
    return o;
}

// A POSIX TZ rule as Home Assistant sends it: printable and bounded, and not a file name. musl reads TZ
// as a zoneinfo path when it starts with ':' or has a '/' before the first ','; a '/' after it is the
// rule's switch time ("CET-1CEST,M3.5.0,M10.5.0/3").
bool ClockSync::tz_rule_ok(const std::string& tz) {
    if (tz.empty() || tz.size() > 100 || tz[0] == ':') return false;
    for (unsigned char c : tz) if (c < 0x20 || c > 0x7e) return false;
    size_t slash = tz.find('/');
    return slash == std::string::npos || tz.find(',') < slash;
}

void ClockSync::start() {
    if (!manage_) return;
    by_ha_ = access(TIME_HA_FLAG, F_OK) == 0;     // (a restart keeps the hand-over)
    ha_seen_ms_ = sl::mono_ms();                  // (a restart with the clock Home Assistant's: grace first)
    std::string z;
    if (sl::fs::read_all("/etc/localtime", &z, 4096)) {
        size_t e = z.size() > 1 ? z.rfind('\n', z.size() - 2) : std::string::npos;
        if (z.rfind("TZif", 0) == 0 && e != std::string::npos) tz_ = z.substr(e + 1, z.size() - e - 2);
    }
    // TZ is set on the main thread only (here, before other threads, and in tick()), under the log's zone lock,
    // which every localtime_r of ours takes too
    if (!tz_.empty()) {
        std::lock_guard<std::mutex> z(sl::log::zone_mutex());
        setenv("TZ", tz_.c_str(), 1);   // NOLINT(concurrency-mt-unsafe)
        tzset();
    }
}

void ClockSync::from_ha(uint32_t epoch, const std::string& tz) {
    if (!manage_) return;
    // whole seconds, cut off where Home Assistant read its clock: half a second later on average
    timespec now{};
    clock_gettime(CLOCK_REALTIME, &now);
    double target = epoch + 0.5, have = now.tv_sec + now.tv_nsec / 1e9, diff = target - have;
    bool stepped = false;
    if (diff > 1.5 || diff < -1.5) {      // within that, its resolution says nothing
        timespec t{static_cast<time_t>(epoch), 500000000L};
        stepped = clock_settime(CLOCK_REALTIME, &t) == 0;
        if (!stepped) LOGW("clock", "settime: %s", sl::log::err().c_str());
    }
    bool first;
    {
        std::lock_guard<std::mutex> l(mu_);
        first = !by_ha_;
        if (first) {
            by_ha_ = true;
            sl::fs::write_atomic(TIME_HA_FLAG, "", 0644);
            sl::proc::run({"/usr/bin/pkill", "-x", "ntpd"});
        }
        set_at_ = epoch;
    }
    if (first || stepped)
        LOGI("clock", "from Home Assistant%s (it was %+.1f s off)%s", stepped ? ", set" : "", -diff,
             first ? "; ntpd stopped" : "");
    // (no hwclock: the Link has no RTC device the kernel can use; at boot the clock starts wherever lk left it)
    if (tz_rule_ok(tz)) {
        std::lock_guard<std::mutex> l(mu_);
        if (tz != tz_) {
            std::string z = tzif_from_posix(tz);
            if (sl::fs::write_atomic(TZ_SAVED, z, 0644) && sl::fs::write_atomic("/etc/localtime", z, 0644)) {
                tz_ = tz;
                tz_pending_ = tz;
                LOGI("clock", "timezone %s, from Home Assistant", tz.c_str());
            }
        }
    }
}

void ClockSync::tick(const std::string& mode, bool ha_keyed) {
    if (!manage_) return;
    std::string tz;
    {
        std::lock_guard<std::mutex> l(mu_);
        tz.swap(tz_pending_);
    }
    if (!tz.empty()) {
        std::lock_guard<std::mutex> z(sl::log::zone_mutex());
        setenv("TZ", tz.c_str(), 1);   // NOLINT(concurrency-mt-unsafe): the main thread, under the zone lock
        tzset();
    }
    const int64_t now = sl::mono_ms();
    if (now < next_check_ms_) return;
    next_check_ms_ = now + 5000;
    if (ha_keyed) ha_seen_ms_ = now;
    bool back_to_ntp = false;
    {
        std::lock_guard<std::mutex> l(mu_);
        if (mode == "ha" && access(TIME_HA_FLAG, F_OK) != 0) {
            sl::fs::write_atomic(TIME_HA_FLAG, "", 0644);        // before Home Assistant's first answer too
            sl::proc::run({"/usr/bin/pkill", "-x", "ntpd"});
            LOGI("clock", "Home Assistant only, ntpd stopped");
        }
        if (by_ha_ && (mode == "ntp" || (mode == "auto" && now - ha_seen_ms_ > HA_GONE_MS))) {
            by_ha_ = false;
            back_to_ntp = true;
        }
        if (mode == "ntp" && access(TIME_HA_FLAG, F_OK) == 0) back_to_ntp = true;
    }
    if (back_to_ntp) {
        unlink(TIME_HA_FLAG);
        LOGI("clock", "back to NTP (%s)", mode == "ntp" ? "the setting" : "Home Assistant gone");
        sl::proc::run({"/usr/local/bin/link-net", "ntp"}, false);
    }
}

void ClockSync::json(sl::Json& j) const {
    timespec now{};
    clock_gettime(CLOCK_REALTIME, &now);
    std::lock_guard<std::mutex> l(mu_);
    char text[48] = "";
    time_t secs = now.tv_sec;
    tm lt{};
    {
        std::lock_guard<std::mutex> z(sl::log::zone_mutex());
        if (localtime_r(&secs, &lt)) strftime(text, sizeof text, "%Y-%m-%d %H:%M:%S %Z", &lt);
    }
    j.add("clock_text", text).add("clock", static_cast<long long>(now.tv_sec))
        .add("clock_source", manage_ ? (by_ha_ ? "Home Assistant" : "NTP") : "")
        .add("clock_set", static_cast<long long>(set_at_)).add("tz", tz_);
}
