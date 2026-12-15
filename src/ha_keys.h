// sendspin-link: the keys of Home Assistant's entities (esphome_api.h).  A promise: Home Assistant keeps an entity by
// its key, so a new entity takes a new key and a removed one's key is never used again
#pragma once

#include <cstdint>

enum : uint32_t {
    // settings (settings_schema.cpp)
    HK_INPUT = 1, HK_PRIORITY, HK_LINE_OUT, HK_LINE_LEVEL, HK_MAX_VOLUME, HK_THRESHOLD, HK_HOLD, HK_KNOB, HK_BUTTON,
    HK_LED_BRIGHTNESS, HK_LED_VOLUME, HK_LINE_IN,
    HK_SUB_OUT = 13, HK_SUB_XOVER, HK_SUB_LEVEL, HK_SUB_POLARITY, HK_MAINS_HP, HK_STATUS_LIGHT, HK_DIGITAL_OUT,
    // status
    HK_SIGNAL = 20, HK_LEVEL, HK_CUR_INPUT, HK_HEADPHONES, HK_STREAMING,
    HK_CONNECTION = 25, HK_WIFI_SIGNAL, HK_SOC_TEMP, HK_UNDERRUNS, HK_OVERRUNS,
    // actions
    HK_RESTART = 30,
    // added later (settings, status, actions alike: each new one takes the next number)
    HK_KNOB_TARGET = 31, HK_MA_CONNECTED, HK_LAST_RESTART, HK_REBOOT, HK_LINE_IN_GAIN, HK_CLIPPING, HK_SUB_DELAY,
    HK_TEST_TONE, HK_BASS, HK_TREBLE, HK_BALANCE, HK_RCA_MONO, HK_MONITOR,
    HK_HP_MUTES_RCA, HK_VISUALIZER, HK_BUTTON_COLOR, HK_BLUETOOTH, HK_BT_PAIR, HK_BT_STATE,
};
