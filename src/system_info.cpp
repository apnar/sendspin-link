// sendspin-link: the system's state (system_info.h)
#include "system_info.h"

#include <climits>
#include <cmath>

#include "util/fs.h"
#include "util/text.h"

namespace fs = sl::fs;

// The SoC's temperature in °C (the thermal zone of the mainline kernel), NAN where there is none
float soc_temp() {
    long mc = fs::read_long("/sys/class/thermal/thermal_zone0/temp", LONG_MIN);
    return mc == LONG_MIN ? NAN : static_cast<float>(mc) / 1000.0f;
}

// The CPU, its supply and the thermal limits (mainline kernel), for the settings page's System panel: read-only,
// straight from sysfs when the page asks.  "" where there is no cpufreq (the PC build).
std::string system_json() {
    auto sysfs_long = [](const std::string& p) { return fs::read_long(p, -1); };
    auto sysfs_str = [](const std::string& p) { return fs::read_word(p); };
    const std::string c = "/sys/devices/system/cpu/cpu0/cpufreq/";
    long cur = sysfs_long(c + "scaling_cur_freq");
    if (cur < 0) return "";
    // the regulator named vproc (the RT5738), found once (a function-local static: thread-safe initialisation)
    static const std::string vproc = [] {
        for (int i = 0; i < 32; i++) {
            std::string r = "/sys/class/regulator/regulator." + std::to_string(i) + "/";
            if (fs::read_word(r + "name") == "vproc") return r;
        }
        return std::string();
    }();
    sl::Json j;
    j.add("cpu_khz", cur).add("cpu_min_khz", sysfs_long(c + "cpuinfo_min_freq")).add("cpu_max_khz", sysfs_long(c + "cpuinfo_max_freq"))
        .add("cap_khz", sysfs_long(c + "scaling_max_freq")).add("governor", sysfs_str(c + "scaling_governor"));
    if (!vproc.empty())
        j.add("vproc_uv", sysfs_long(vproc + "microvolts")).add("vproc_min_uv", sysfs_long(vproc + "min_microvolts"))
            .add("vproc_max_uv", sysfs_long(vproc + "max_microvolts"));
    // the thermal zone's trip points (passive: the CPUs slow down; critical: the kernel powers off) and its cooling
    const std::string z = "/sys/class/thermal/thermal_zone0/";
    for (int t = 0; t < 4; t++) {
        std::string type = sysfs_str(z + "trip_point_" + std::to_string(t) + "_type");
        if (type.empty()) break;
        long mc = sysfs_long(z + "trip_point_" + std::to_string(t) + "_temp");
        if (type == "passive") j.add("throttle_mc", mc);
        else if (type == "critical") j.add("critical_mc", mc);
    }
    long st = sysfs_long(z + "cdev0/cur_state"), mx = sysfs_long(z + "cdev0/max_state");
    if (st >= 0) j.add("cooling_state", st).add("cooling_max", mx);
    if (double l1 = fs::read_double("/proc/loadavg", -1); l1 >= 0) j.add("load", l1, 2);
    return j.str();
}
