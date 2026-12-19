// sendspin-link: Home Assistant (esphome_api.h): the API's handlers, the status entities' states, their updates
#include <cmath>
#include <memory>

#include "app.h"
#include "ha_bridge.h"
#include "system_info.h"
#include "util/clock.h"
#include "util/log.h"
#include "util/netinfo.h"
#include "util/proc.h"

#ifndef SENDSPIN_LINK_VERSION
#define SENDSPIN_LINK_VERSION "dev"
#endif

void App::start_api() {
    if (!opt_.esphome_port) return;
    EsphomeApi::Handlers ah;
    ah.device = [this] {
        EsphomeApi::Device d;
        d.node = node_;
        {
            std::lock_guard<std::mutex> l(cfg_mu_);
            d.friendly = cfg_.name;
        }
        d.mac = mac_;
        d.version = SENDSPIN_LINK_VERSION;
        d.model = hw_->caps().model;
        d.web_port = static_cast<uint16_t>(opt_.web_port);
        return d;
    };
    // (the SoC's temperature on an Echo alone: a PC's own thermal zone is no business of Home Assistant's here)
    // (built once: the list does not change while the player runs, and publishing a state looks it up)
    auto list = std::make_shared<const std::vector<EsphomeApi::Entity>>(
        ha_entities(hw_->caps(), ON_DEVICE && net_.enabled(), ON_DEVICE && !std::isnan(soc_temp())));
    ah.entities = [list] { return list; };
    ah.state = [this](uint32_t key) { return ha_state(key); };
    ah.command = [this](uint32_t key, const EsphomeApi::State& v) { ha_command(key, v); };
    ah.sendspin_client_id = [this] { return client_id_; };
    ah.pairing_token = [this] { return pairing_token_; };
    if (ON_DEVICE) {
        ah.want_time = [this] {
            std::lock_guard<std::mutex> l(cfg_mu_);
            return cfg_.time_source != "ntp";
        };
        ah.time = [this](uint32_t epoch, const std::string& tz) { clock_.from_ha(epoch, tz); };
    }
    api_ = std::make_unique<EsphomeApi>(static_cast<uint16_t>(opt_.esphome_port), opt_.state + "/config/esphome-key", ah);
    api_raw_ = api_.get();
    api_->on_key_changed = [this] {   // set before the thread starts
        std::lock_guard<std::mutex> l(mdns_txt_mu_);
        if (mdns_esphome_txt_) mdns_esphome_txt_();
    };
    if (!api_->start()) {
        api_.reset();
        return;
    }
    // The device for Home Assistant's zeroconf discovery: the node name as the instance, as ESPHome announces it
    if (!announce_) return;
    std::string friendly;
    {
        std::lock_guard<std::mutex> l(cfg_mu_);
        friendly = cfg_.name;
    }
    std::string mac_plain;
    for (char ch : mac_)
        if (ch != ':') mac_plain += static_cast<char>(tolower(static_cast<unsigned char>(ch)));
    EsphomeApi* api = api_.get();
    auto txt = [api, mac_plain, friendly] {
        // with a key Home Assistant asks for it when the device is added; without, it adds it and sets one
        return std::vector<std::string>{"mac=" + mac_plain, "friendly_name=" + friendly,
                                        std::string("version=") + EsphomeApi::ESPHOME_VERSION, "platform=sendspin-link",
                                        std::string("network=") + (sl::net::linknet_iface() == "wlan0" ? "wifi" : "ethernet"),
                                        std::string(api->has_key() ? "api_encryption=" : "api_encryption_supported=") +
                                            EsphomeApi::NOISE_NAME};
    };
    int idx = announce_->add({node_, "_esphomelib._tcp", static_cast<uint16_t>(opt_.esphome_port), txt()});
    MdnsResponder* announce = announce_.get();
    std::lock_guard<std::mutex> l(mdns_txt_mu_);
    mdns_esphome_txt_ = [announce, idx, txt] { announce->set_txt(idx, txt()); };
}

EsphomeApi::State App::ha_state(uint32_t key) {
    EsphomeApi::State st;
    std::lock_guard<std::mutex> l(cfg_mu_);
    if (ha_setting_state(cfg_, key, &st)) return st;
    const Status& s = status_;
    switch (key) {
        case HK_SIGNAL: st.b = s.signal; st.missing = !cap_; break;
        case HK_STREAMING: st.b = s.streaming; st.missing = !cap_; break;
        case HK_LEVEL: st.f = static_cast<float>(std::lround(s.level)); st.missing = !cap_; break;
        case HK_CUR_INPUT: st.s = ha_input_label(s.input); break;
        case HK_HEADPHONES: st.b = s.headphones; break;
        case HK_CONNECTION:
            st.s = s.iface == "wlan0" ? "Wi-Fi" : s.iface == "eth0" ? "Ethernet" : "";
            st.missing = s.iface.empty();
            break;
        case HK_WIFI_SIGNAL:
            st.f = static_cast<float>(s.wifi_signal);
            st.missing = s.iface != "wlan0" || !s.wifi_signal;
            break;
        case HK_SOC_TEMP: st.f = s.soc_temp; st.missing = std::isnan(s.soc_temp); break;
        case HK_UNDERRUNS: st.f = static_cast<float>(s.underruns + s.out_stalls); break;
        case HK_OVERRUNS: st.f = static_cast<float>(s.overruns + s.in_stalls); st.missing = !cap_; break;
        case HK_MA_CONNECTED: st.b = s.connected; break;
        case HK_CLIPPING: st.b = s.clipping; st.missing = !cap_; break;
        case HK_LAST_RESTART: st.s = start_reason_; break;
        case HK_BT_STATE: st.s = s.bluetooth; st.missing = s.bluetooth.empty(); break;
        default: st.missing = true;
    }
    return st;
}

void App::ha_command(uint32_t key, const EsphomeApi::State& v) {
    std::map<std::string, std::string> form;
    if (!ha_setting_command(key, v, &form)) {
        if (key == HK_RESTART) {
            LOGI("restart", "asked by Home Assistant");
            restart_for("restarted from Home Assistant", 300);
        } else if (key == HK_TEST_TONE) {
            LOGI("tone", "asked by Home Assistant: %s", one_line(test_tone()).c_str());
        } else if (key == HK_BT_PAIR) {
            LOGI("bt-audio", "pairing asked by Home Assistant: %s",
                 one_line(bluetooth_action({{"action", "pair"}})).c_str());
        } else if (key == HK_REBOOT && net_.enabled()) {
            LOGI("reboot", "asked by Home Assistant");
            sl::proc::run({"/sbin/reboot"}, false);
        }
        return;
    }
    std::string err;
    {
        std::lock_guard<std::mutex> l(cfg_mu_);
        err = change_settings(form, nullptr);
    }
    if (!err.empty()) LOGW("esphome", "a command refused: %s", one_line(err).c_str());
    // the state Home Assistant shows: the new one, or the old one back (api_raw_: this runs on the API's own threads,
    // which its destructor joins while api_ is already reset)
    api_raw_->publish(key);
}

// Status changes to Home Assistant (outside cfg_mu_: the states take it).  The level at most every 10 s and only by
// a whole dB or more: it moves all the time, and Home Assistant records every state.  The Wi-Fi signal at most every
// 30 s by 2 dB, the temperature at most every 30 s by 1 °C
void App::publish_status() {
    if (!api_) return;
    std::vector<uint32_t> keys;
    Status st;
    {
        std::lock_guard<std::mutex> l(cfg_mu_);
        st = status_;
    }
    const int64_t now = sl::mono_ms();
    if (!told_any_ || st.signal != told_.signal) keys.push_back(HK_SIGNAL);
    if (!told_any_ || st.connected != told_.connected) keys.push_back(HK_MA_CONNECTED);
    if (ON_DEVICE && (!told_any_ || st.clipping != told_.clipping)) keys.push_back(HK_CLIPPING);
    if (!told_any_ || st.streaming != told_.streaming) keys.push_back(HK_STREAMING);
    if (!told_any_ || st.input != told_.input) keys.push_back(HK_CUR_INPUT);
    if (!told_any_ || st.headphones != told_.headphones) keys.push_back(HK_HEADPHONES);
    if (ON_DEVICE && (!told_any_ || st.bluetooth != told_.bluetooth)) keys.push_back(HK_BT_STATE);
    if (!told_any_ || st.iface != told_.iface) {
        keys.push_back(HK_CONNECTION);
        keys.push_back(HK_WIFI_SIGNAL);
        if (told_any_) {   // the announcement's network= follows (ethernet, wifi)
            std::lock_guard<std::mutex> l(mdns_txt_mu_);
            if (mdns_esphome_txt_) mdns_esphome_txt_();
        }
    } else if (now - signal_told_ms_ >= 30000 && std::abs(st.wifi_signal - signal_told_) >= 2) {
        keys.push_back(HK_WIFI_SIGNAL);
        signal_told_ms_ = now;
        signal_told_ = st.wifi_signal;
    }
    if (!std::isnan(st.soc_temp) &&
        (!told_any_ || std::isnan(temp_told_) || (now - temp_told_ms_ >= 30000 && std::fabs(st.soc_temp - temp_told_) >= 1.0f))) {
        keys.push_back(HK_SOC_TEMP);
        temp_told_ms_ = now;
        temp_told_ = st.soc_temp;
    }
    // the glitch counters at most every 30 s
    if (ON_DEVICE) {
        const uint32_t under = st.underruns + st.out_stalls, over = st.overruns + st.in_stalls;
        if (!told_any_ || (now - xruns_told_ms_ >= 30000 && (under != under_told_ || over != over_told_))) {
            if (!told_any_ || under != under_told_) keys.push_back(HK_UNDERRUNS);
            if (!told_any_ || over != over_told_) keys.push_back(HK_OVERRUNS);
            xruns_told_ms_ = now;
            under_told_ = under;
            over_told_ = over;
        }
    }
    if (now - level_told_ms_ >= 10000 && std::lround(st.level) != std::lround(told_.level)) {
        keys.push_back(HK_LEVEL);
        level_told_ms_ = now;
        told_.level = st.level;
    }
    const float level = told_.level;
    told_ = st;
    told_.level = level;
    told_any_ = true;
    for (uint32_t k : keys) api_->publish(k);
    if (ON_DEVICE && now >= next_time_ask_ms_) {   // (ask_time_all asks each connection at most every 6 h)
        next_time_ask_ms_ = now + 60000;
        api_->ask_time_all();
    }
}
