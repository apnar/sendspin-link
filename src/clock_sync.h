// sendspin-link: the wall clock (Linux on the Link).  Sendspin keeps its own clock against the server, so this one is
// only for logs and the time of day: from Home Assistant while it is connected (the time in whole seconds and its
// timezone, over the keyed connection), else ntpd with the network settings' servers (time_source; docs/settings.md
// "Time").  On a PC (manage false) nothing is touched: the status only reports the time
#pragma once

#include <cstdint>
#include <mutex>
#include <string>

#include "util/text.h"

class ClockSync {
public:
    explicit ClockSync(bool manage) : manage_(manage) {}

    // At start, before other threads: the zone /etc/localtime holds becomes this process's TZ
    void start();
    // Home Assistant's time and zone (the API's thread): steps the clock when it is off by more than its resolution,
    // stops ntpd the first time, keeps the zone for the main loop to apply
    void from_ha(uint32_t epoch, const std::string& tz);
    // Main loop (every call; it checks every 5 s): time_source's hand-over.  ntp keeps ntpd; ha never runs it; auto
    // takes Home Assistant's time while a keyed connection is there and gives the clock back to ntpd when none was
    // for 10 minutes.  Also applies a new zone to this process (TZ is only ever set on the main thread)
    void tick(const std::string& mode, bool ha_keyed);
    // The status page's clock fields: clock_text, clock, clock_source, clock_set, tz
    void json(sl::Json& j) const;

    // Pure helpers (tests): a minimal TZif file whose footer is the POSIX rule; whether a rule is acceptable
    static std::string tzif_from_posix(const std::string& posix);
    static bool tz_rule_ok(const std::string& tz);

private:
    const bool manage_;
    mutable std::mutex mu_;
    bool by_ha_ = false;          // Home Assistant has the clock (ntpd stopped)
    int64_t set_at_ = 0;          // when Home Assistant last set it (Unix time), 0: not yet
    std::string tz_;              // the zone in /etc/localtime (a POSIX rule)
    std::string tz_pending_;      // a new zone for this process's TZ, applied by tick()
    int64_t next_check_ms_ = 0, ha_seen_ms_ = 0;
};
