// sendspin-link: the monotonic clock every part times itself by (never the wall clock, which Home Assistant or NTP
// may set at any moment)
#pragma once

#include <chrono>
#include <cstdint>

namespace sl {

inline int64_t mono_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}
inline int64_t mono_s() { return mono_ms() / 1000; }

}  // namespace sl
