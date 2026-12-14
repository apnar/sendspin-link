// sendspin-link: the monotonic clock every part times itself by (never the wall clock, which Home Assistant or NTP
// may set at any moment)
#pragma once

#include <time.h>

#include <chrono>
#include <cstdint>

namespace sl {

inline int64_t mono_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}
inline int64_t mono_s() { return mono_ms() / 1000; }

// sendspin-cpp's clock (platform_time_us on Linux: CLOCK_MONOTONIC_RAW), for the times the audio code hands it
inline int64_t audio_us() {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC_RAW, &ts);
    return static_cast<int64_t>(ts.tv_sec) * 1000000 + ts.tv_nsec / 1000;
}

}  // namespace sl
