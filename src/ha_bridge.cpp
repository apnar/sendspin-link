// sendspin-link: Home Assistant's view (ha_bridge.h)
#include "ha_bridge.h"

#include "board.h"

#include <cmath>
#include <tuple>

namespace {

using E = EsphomeApi::Entity;
using K = EsphomeApi::Kind;

E setting_entity(const SettingDef& d) {
    E e{};
    e.key = d.ha.key;
    e.object_id = d.ha.object_id;
    e.name = d.ha.name;
    e.icon = d.ha.icon;
    e.unit = d.ha.unit;
    e.device_class = d.ha.device_class;
    e.category = EsphomeApi::CONFIG;
    switch (d.type) {
        case SettingDef::BOOL: e.kind = K::SWITCH; break;
        case SettingDef::CHOICE:
            e.kind = K::SELECT;
            for (const auto& c : d.choices) e.options.emplace_back(c.label);
            break;
        default:
            e.kind = K::NUMBER;
            e.min = static_cast<float>(d.lo);
            e.max = static_cast<float>(d.hi);
            e.step = d.ha.step;
            e.mode = d.ha.mode;
    }
    return e;
}

E entity(K kind, uint32_t key, const char* object_id, const char* name, const char* icon, const char* device_class,
         int category) {
    E e{};
    e.kind = kind;
    e.key = key;
    e.object_id = object_id;
    e.name = name;
    e.icon = icon;
    e.device_class = device_class;
    e.category = category;
    return e;
}

}  // namespace

std::vector<EsphomeApi::Entity> ha_entities(const BoardCaps& caps, bool net, bool soc_temp) {
    const bool hw = caps.hardware, in = caps.inputs;
    std::vector<E> v;
    for (const auto& d : settings_schema())
        if (d.ha.key && (hw || !d.ha.hw) && board_offers(caps, d)) v.push_back(setting_entity(d));
    if (in) {
        v.push_back(entity(K::BINARY_SENSOR, HK_SIGNAL, "input_signal", "Input signal", "", "sound", EsphomeApi::NONE));
        v.push_back(entity(K::BINARY_SENSOR, HK_STREAMING, "line_in_streaming_now", "Line-in streaming now",
                           "mdi:access-point", "running", EsphomeApi::NONE));
        E lvl = entity(K::SENSOR, HK_LEVEL, "input_level", "Input level", "mdi:waveform", "", EsphomeApi::DIAGNOSTIC);
        lvl.unit = "dBFS";
        lvl.decimals = 0;
        lvl.state_class = 1;
        v.push_back(lvl);
    }
    if (hw) {
        if (in)
            v.push_back(entity(K::TEXT_SENSOR, HK_CUR_INPUT, "current_input", "Current input", "mdi:import", "",
                               EsphomeApi::NONE));
        if (caps.headphones)
            v.push_back(entity(K::BINARY_SENSOR, HK_HEADPHONES, "headphones", "Headphones", "", "plug",
                               EsphomeApi::DIAGNOSTIC));
        if (in)
            v.push_back(entity(K::BINARY_SENSOR, HK_CLIPPING, "line_in_clipping", "Line-in clipping", "mdi:waveform",
                               "problem", EsphomeApi::DIAGNOSTIC));
        v.push_back(entity(K::TEXT_SENSOR, HK_BT_STATE, "bluetooth", "Bluetooth", "mdi:bluetooth", "", EsphomeApi::NONE));
        // since the player started (a restart starts them again: total_increasing)
        for (auto [key, id, name] : {std::tuple{HK_UNDERRUNS, "output_underruns", "Output underruns"},
                                     std::tuple{HK_OVERRUNS, "line_in_overruns", "Line-in overruns"}}) {
            if (key == HK_OVERRUNS && !in) continue;
            E x = entity(K::SENSOR, key, id, name, "mdi:waveform", "", EsphomeApi::DIAGNOSTIC);
            x.decimals = 0;
            x.state_class = 2;
            v.push_back(x);
        }
    }
    if (net) {
        v.push_back(entity(K::TEXT_SENSOR, HK_CONNECTION, "connection", "Connection", "mdi:lan-connect", "",
                           EsphomeApi::DIAGNOSTIC));
        E sig = entity(K::SENSOR, HK_WIFI_SIGNAL, "wifi_signal", "Wi-Fi signal", "mdi:wifi", "signal_strength",
                       EsphomeApi::DIAGNOSTIC);
        sig.unit = "dBm";
        sig.state_class = 1;
        v.push_back(sig);
    }
    if (soc_temp) {
        E t = entity(K::SENSOR, HK_SOC_TEMP, "soc_temperature", "SoC temperature", "mdi:thermometer", "temperature",
                     EsphomeApi::DIAGNOSTIC);
        t.unit = "°C";
        t.state_class = 1;
        v.push_back(t);
    }
    v.push_back(entity(K::BINARY_SENSOR, HK_MA_CONNECTED, "music_assistant", "Music Assistant", "mdi:music",
                       "connectivity", EsphomeApi::DIAGNOSTIC));
    v.push_back(entity(K::TEXT_SENSOR, HK_LAST_RESTART, "last_restart", "Last restart", "mdi:restart-alert", "",
                       EsphomeApi::DIAGNOSTIC));
    v.push_back(entity(K::BUTTON, HK_RESTART, "restart", "Restart", "", "restart", EsphomeApi::CONFIG));
    if (hw) v.push_back(entity(K::BUTTON, HK_TEST_TONE, "test_tone", "Test tone", "mdi:sine-wave", "", EsphomeApi::CONFIG));
    if (hw)
        v.push_back(entity(K::BUTTON, HK_BT_PAIR, "bluetooth_pairing", "Pair a phone over Bluetooth", "mdi:bluetooth-connect",
                           "", EsphomeApi::CONFIG));
    if (net) v.push_back(entity(K::BUTTON, HK_REBOOT, "reboot", "Reboot", "mdi:restart", "restart", EsphomeApi::CONFIG));
    return v;
}

bool ha_setting_state(const Settings& s, uint32_t key, EsphomeApi::State* out) {
    const SettingDef* d = setting_def(key);
    if (!d) return false;
    switch (d->type) {
        case SettingDef::BOOL: out->b = s.*d->flag; break;
        case SettingDef::INT: out->f = static_cast<float>(s.*d->num); break;
        case SettingDef::CHOICE:
            out->s.clear();
            for (const auto& c : d->choices)
                if (s.*d->str == c.value) out->s = c.label;
            break;
        default: out->missing = true;
    }
    return true;
}

bool ha_setting_command(uint32_t key, const EsphomeApi::State& v, std::map<std::string, std::string>* form) {
    const SettingDef* d = setting_def(key);
    if (!d) return false;
    std::string& x = (*form)[d->key];
    switch (d->type) {
        case SettingDef::BOOL: x = v.b ? "on" : "off"; break;
        case SettingDef::INT: x = std::to_string(static_cast<int>(std::lround(v.f))); break;
        case SettingDef::CHOICE:
            x.clear();   // an unknown label: refused by settings_apply
            for (const auto& c : d->choices)
                if (v.s == c.label) x = c.value;
            break;
        default: form->erase(d->key); return false;
    }
    return true;
}

std::string ha_input_label(const std::string& input) {
    return input == "RCA" ? "RCA" : input == "optical" ? "Optical" : input == "coax" ? "Coaxial" : "Off";
}
