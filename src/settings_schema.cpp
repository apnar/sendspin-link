// sendspin-link: each setting once (settings.h, SettingDef).  The order is settings.conf's
#include "ha_keys.h"
#include "settings.h"

namespace {

using D = SettingDef;
using S = Settings;

std::vector<SettingDef> make() {
    std::vector<SettingDef> v;
    auto add = [&](SettingDef d) { v.push_back(std::move(d)); };
    add({.key = "name", .type = D::TEXT, .str = &S::name, .hi = 63, .restart = true});
    add({.key = "input", .type = D::CHOICE, .str = &S::input,
         .choices = {{"auto", "Automatic"}, {"rca", "RCA"}, {"optical", "Optical"}, {"coax", "Coaxial"}},
         .need = D::INPUTS,
         .ha = {.key = HK_INPUT, .object_id = "input", .name = "Input", .icon = "mdi:import", .hw = true}});
    add({.key = "auto_priority", .type = D::CHOICE, .str = &S::auto_priority,
         .choices = {{"optical", "Optical first"}, {"coax", "Coaxial first"}},
         .need = D::INPUTS,
         .ha = {.key = HK_PRIORITY, .object_id = "digital_input_priority", .name = "Digital input priority",
                .icon = "mdi:sort", .hw = true}});
    add({.key = "line_in", .type = D::BOOL, .flag = &S::line_in, .restart = true,
         .need = D::INPUTS,
         .ha = {.key = HK_LINE_IN, .object_id = "line_in_streaming", .name = "Line-in streaming",
                .icon = "mdi:record-player"}});
    add({.key = "hires", .type = D::CHOICE, .str = &S::hires,
         .choices = {{"96", "Up to 96 kHz"}, {"48", "Up to 48 kHz"}}, .restart = true,
         .need = D::STEREO});   // (a woofer's output takes 48 kHz only)
    add({.key = "line_in_bits", .type = D::CHOICE, .str = &S::line_in_bits,
         .choices = {{"24", "24-bit"}, {"16", "16-bit"}}, .restart = true, .need = D::INPUTS});
    add({.key = "line_in_gain", .type = D::INT, .num = &S::line_in_gain, .lo = -15, .hi = 15, .range = "-15 to +15 dB",
         .need = D::INPUTS,
         .ha = {.key = HK_LINE_IN_GAIN, .object_id = "rca_input_gain", .name = "RCA input gain", .icon = "mdi:knob",
                .unit = "dB", .mode = 1, .hw = true}});
    add({.key = "monitor", .type = D::CHOICE, .str = &S::monitor,
         .choices = {{"off", "Off"}, {"no_server", "While Music Assistant is away"}, {"idle", "Whenever nothing else plays"}},
         .need = D::INPUTS,
         .ha = {.key = HK_MONITOR, .object_id = "play_input_here", .name = "Play the input here", .icon = "mdi:speaker-play",
                .hw = true}});
    add({.key = "bluetooth_audio", .type = D::BOOL, .flag = &S::bluetooth_audio,
         .ha = {.key = HK_BLUETOOTH, .object_id = "bluetooth_audio", .name = "Bluetooth audio", .icon = "mdi:bluetooth-audio",
                .hw = true}});
    add({.key = "signal_threshold", .type = D::INT, .num = &S::signal_threshold, .lo = -90, .hi = -10,
         .range = "-90 to -10 dBFS",
         .need = D::INPUTS,
         .ha = {.key = HK_THRESHOLD, .object_id = "signal_threshold", .name = "Signal threshold", .icon = "mdi:waveform",
                .unit = "dBFS", .mode = 2}});
    add({.key = "signal_hold", .type = D::INT, .num = &S::signal_hold, .lo = 1, .hi = 600, .range = "1 to 600 seconds",
         .need = D::INPUTS,
         .ha = {.key = HK_HOLD, .object_id = "silence_before_stopped", .name = "Silence before stopped",
                .icon = "mdi:timer-sand", .unit = "s", .device_class = "duration", .mode = 1}});
    add({.key = "line_out", .type = D::CHOICE, .str = &S::line_out,
         .choices = {{"variable", "Volume-controlled"}, {"fixed", "Fixed line level"}},
         .need = D::LINE_OUT,
         .ha = {.key = HK_LINE_OUT, .object_id = "rca_outputs", .name = "RCA outputs", .icon = "mdi:export", .hw = true}});
    add({.key = "line_out_level", .type = D::INT, .num = &S::line_out_level, .lo = 0, .hi = 100, .range = "0 to 100 %",
         .need = D::LINE_OUT,
         .ha = {.key = HK_LINE_LEVEL, .object_id = "rca_fixed_level", .name = "RCA fixed level",
                .icon = "mdi:volume-equal", .unit = "%", .mode = 2, .hw = true}});
    add({.key = "digital_out", .type = D::CHOICE, .str = &S::digital_out,
         .choices = {{"fixed", "As the stream is"}, {"variable", "Volume-controlled"}},
         .need = D::DIGITAL_OUT,
         .ha = {.key = HK_DIGITAL_OUT, .object_id = "optical_coax_outputs", .name = "Optical/coax outputs",
                .icon = "mdi:export", .hw = true}});
    add({.key = "max_volume", .type = D::INT, .num = &S::max_volume, .lo = 10, .hi = 100, .range = "10 to 100 %",
         .ha = {.key = HK_MAX_VOLUME, .object_id = "maximum_volume", .name = "Maximum volume", .icon = "mdi:volume-high",
                .unit = "%", .mode = 2}});
    add({.key = "sub_out", .type = D::CHOICE, .str = &S::sub_out,
         .choices = {{"lowpass", "Low-pass (Link crossover)"}, {"full", "Full range"}, {"off", "Off"}},
         .need = D::SUB_OUT,
         .ha = {.key = HK_SUB_OUT, .object_id = "sub_out", .name = "Sub out", .icon = "mdi:speaker", .hw = true}});
    add({.key = "sub_crossover", .type = D::INT, .num = &S::sub_crossover, .lo = 40, .hi = 200, .range = "40 to 200 Hz",
         .need = D::CROSSOVER,
         .ha = {.key = HK_SUB_XOVER, .object_id = "sub_crossover", .name = "Sub crossover", .icon = "mdi:sine-wave",
                .unit = "Hz", .device_class = "frequency", .step = 5, .mode = 2, .hw = true}});
    add({.key = "sub_level", .type = D::INT, .num = &S::sub_level, .lo = -12, .hi = 12, .range = "-12 to +12 dB",
         .need = D::CROSSOVER,
         .ha = {.key = HK_SUB_LEVEL, .object_id = "sub_level", .name = "Sub level", .icon = "mdi:tune-vertical",
                .unit = "dB", .mode = 2, .hw = true}});
    add({.key = "sub_polarity", .type = D::CHOICE, .str = &S::sub_polarity,
         .choices = {{"normal", "Normal"}, {"inverted", "Inverted"}},
         .need = D::CROSSOVER,
         .ha = {.key = HK_SUB_POLARITY, .object_id = "sub_polarity", .name = "Sub polarity",
                .icon = "mdi:swap-vertical", .hw = true}});
    add({.key = "sub_delay", .type = D::INT, .num = &S::sub_delay, .lo = 0, .hi = 10, .range = "0 to 10 ms",
         .need = D::CROSSOVER,
         .ha = {.key = HK_SUB_DELAY, .object_id = "sub_delay", .name = "Sub delay", .icon = "mdi:timer-outline",
                .unit = "ms", .device_class = "duration", .mode = 1, .hw = true}});
    add({.key = "mains_highpass", .type = D::BOOL, .flag = &S::mains_highpass,
         .need = D::SUB_OUT,
         .ha = {.key = HK_MAINS_HP, .object_id = "rca_high_pass", .name = "RCA high-pass at the crossover",
                .icon = "mdi:filter", .hw = true}});
    add({.key = "hp_mutes_rca", .type = D::BOOL, .flag = &S::hp_mutes_rca,
         .need = D::HEADPHONES,
         .ha = {.key = HK_HP_MUTES_RCA, .object_id = "headphones_mute_rca", .name = "Headphones mute the RCA outputs",
                .icon = "mdi:headphones", .hw = true}});
    add({.key = "bass", .type = D::INT, .num = &S::bass, .lo = -12, .hi = 12, .range = "-12 to +12 dB",
         .need = D::STEREO,   // (the RCA pair's tone, crossover.h: a woofer's level is the sub level)
         .ha = {.key = HK_BASS, .object_id = "bass", .name = "Bass", .icon = "mdi:speaker", .unit = "dB", .mode = 2,
                .hw = true}});
    add({.key = "treble", .type = D::INT, .num = &S::treble, .lo = -12, .hi = 12, .range = "-12 to +12 dB",
         .need = D::STEREO,
         .ha = {.key = HK_TREBLE, .object_id = "treble", .name = "Treble", .icon = "mdi:speaker", .unit = "dB",
                .mode = 2, .hw = true}});
    add({.key = "balance", .type = D::INT, .num = &S::balance, .lo = -100, .hi = 100, .range = "-100 (left) to 100 (right)",
         .need = D::STEREO,
         .ha = {.key = HK_BALANCE, .object_id = "balance", .name = "Balance", .icon = "mdi:scale-balance", .step = 5,
                .mode = 2, .hw = true}});
    add({.key = "rca_mono", .type = D::BOOL, .flag = &S::rca_mono,
         .need = D::LINE_OUT,
         .ha = {.key = HK_RCA_MONO, .object_id = "rca_mono", .name = "RCA outputs in mono", .icon = "mdi:speaker-wireless",
                .hw = true}});
    add({.key = "startup_volume", .type = D::LAST_OR_INT, .str = &S::startup_volume, .lo = 0, .hi = 100});
    add({.key = "knob_step", .type = D::INT, .num = &S::knob_step, .lo = 1, .hi = 10, .range = "1 to 10",
         .need = D::KNOB,
         .ha = {.key = HK_KNOB, .object_id = "knob_sensitivity", .name = "Knob sensitivity", .icon = "mdi:knob",
                .mode = 2, .hw = true}});
    add({.key = "knob_target", .type = D::CHOICE, .str = &S::knob_target,
         .choices = {{"player", "This player"}, {"group", "The whole group"}},
         .need = D::KNOB,
         .ha = {.key = HK_KNOB_TARGET, .object_id = "knob_sets", .name = "Knob sets", .icon = "mdi:speaker-multiple",
                .hw = true}});
    add({.key = "button", .type = D::CHOICE, .str = &S::button,
         .choices = {{"play_pause", "Play / pause"}, {"mute", "Mute / unmute"}, {"none", "Nothing"}},
         .ha = {.key = HK_BUTTON, .object_id = "action_button", .name = "Action button",
                .icon = "mdi:gesture-tap-button", .hw = true}});
    add({.key = "visualizer", .type = D::CHOICE, .str = &S::visualizer,
         .choices = {{"off", "Off"}, {"level", "The level"}, {"beat", "The beat"}}, .restart = true,
         .need = D::RING,
         .ha = {.key = HK_VISUALIZER, .object_id = "ring_visualizer", .name = "Ring visualizer", .icon = "mdi:equalizer",
                .hw = true}});
    add({.key = "led_brightness", .type = D::INT, .num = &S::led_brightness, .lo = 0, .hi = 100, .range = "0 to 100 %",
         .ha = {.key = HK_LED_BRIGHTNESS, .object_id = "light_brightness", .name = "Light brightness",
                .icon = "mdi:brightness-6", .unit = "%", .mode = 2, .hw = true}});
    add({.key = "led_volume", .type = D::BOOL, .flag = &S::led_volume,
         .need = D::RING,
         .ha = {.key = HK_LED_VOLUME, .object_id = "show_volume_on_ring", .name = "Show volume on the ring",
                .icon = "mdi:circle-slice-5", .hw = true}});
    add({.key = "status_light", .type = D::BOOL, .flag = &S::status_light,
         .ha = {.key = HK_STATUS_LIGHT, .object_id = "status_light", .name = "Status light", .icon = "mdi:led-on",
                .hw = true}});
    add({.key = "button_color", .type = D::BOOL, .flag = &S::button_color,
         .need = D::RING,
         .ha = {.key = HK_BUTTON_COLOR, .object_id = "button_in_the_music_s_colour", .name = "Button in the music's colour",
                .icon = "mdi:palette", .hw = true}});
    add({.key = "syslog", .type = D::HOST, .str = &S::syslog, .hi = 100});
    add({.key = "time_source", .type = D::CHOICE, .str = &S::time_source,
         .choices = {{"auto", "Automatic"}, {"ntp", "NTP"}, {"ha", "Home Assistant"}}});
    add({.key = "improv", .type = D::BOOL, .flag = &S::improv});
    add({.key = "setup_ap", .type = D::BOOL, .flag = &S::setup_ap});
    add({.key = "web_password", .type = D::PASSWORD, .str = &S::web_password, .hi = 64});
    add({.key = "update_verify", .type = D::BOOL, .flag = &S::update_verify, .guarded = true});
    add({.key = "update_repo", .type = D::REPO, .str = &S::update_repo, .hi = 100, .guarded = true});
    add({.key = "update_key", .type = D::PUBKEY, .str = &S::update_key, .hi = 56, .guarded = true});
    return v;
}

}  // namespace

const std::vector<SettingDef>& settings_schema() {
    static const std::vector<SettingDef> v = make();
    return v;
}

const SettingDef* setting_def(const std::string& key) {
    for (const auto& d : settings_schema())
        if (key == d.key) return &d;
    return nullptr;
}

const SettingDef* setting_def(uint32_t ha_key) {
    if (!ha_key) return nullptr;
    for (const auto& d : settings_schema())
        if (d.ha.key == ha_key) return &d;
    return nullptr;
}

bool Settings::needs_restart(const std::string& key) {
    const SettingDef* d = setting_def(key);
    return d && d->restart;
}

std::string setting_get(const Settings& s, const SettingDef& d) {
    switch (d.type) {
        case D::BOOL: return s.*d.flag ? "on" : "off";
        case D::INT: return std::to_string(s.*d.num);
        default: return s.*d.str;
    }
}
