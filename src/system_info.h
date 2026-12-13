// sendspin-link: the system's state for the settings page's System panel and Home Assistant: read-only, straight from
// sysfs when asked (mainline kernel; "" or NAN where there is none, as on a PC)
#pragma once

#include <string>

float soc_temp();               // °C (the thermal zone), NAN where there is none
std::string system_json();      // the CPU, its supply, the thermal limits and the load, as a JSON object; "" without cpufreq
