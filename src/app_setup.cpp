// sendspin-link: setting the Link up from a phone over Bluetooth (improv.h; docs/setup-from-a-phone.md)
#include <fcntl.h>
#include <unistd.h>

#include <cstdlib>

#include "app.h"
#include "util/fs.h"
#include "util/log.h"
#include "util/netinfo.h"

#ifndef SENDSPIN_LINK_VERSION
#define SENDSPIN_LINK_VERSION "dev"
#endif

void App::start_setup() {
    if (!net_.enabled()) return;
    ImprovHooks ih;
    ih.enabled = [this] {
        std::lock_guard<std::mutex> l(cfg_mu_);
        return cfg_.improv;
    };
    // (tests: /run/sendspin-link.improv-offline makes the Link look offline to the setup alone)
    // set up: Home Assistant adopted the Link, the settings page has a password, or the Link has been on a network
    // (it is somebody's, and its music may need nothing else).  Only a Link that never had one is open to any phone;
    // a set-up Link takes a new network only with the action button.  The mark is kept on userdata: the 10 s hold,
    // which clears the password, does not reopen it
    const std::string been_online = opt_.state + "/been-online";
    ih.online = [been_online] {
        if (sl::fs::exists("/run/sendspin-link.improv-offline") || !sl::net::lan_online()) return false;
        if (!sl::fs::exists(been_online)) {
            static bool told = false;   // (the setup's thread alone)
            int fd = ::open(been_online.c_str(), O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
            if (fd >= 0) {
                ::close(fd);
                LOGI("improv", "on a network: set up from now on (a phone needs the button)");
            } else if (!told) {
                // (userdata full or read-only: the Link stays open to any phone in an outage; said once)
                told = true;
                LOGW("improv", "could not mark the Link as having been online (%s)", sl::log::err().c_str());
            }
        }
        return true;
    };
    ih.set_up = [this, been_online] {
        if (api_ && api_->has_key()) return true;
        if (sl::fs::exists(been_online)) return true;
        std::lock_guard<std::mutex> l(cfg_mu_);
        return !cfg_.web_password.empty();
    };
    {
        std::lock_guard<std::mutex> l(cfg_mu_);
        ih.name = cfg_.name;
    }
    ih.version = SENDSPIN_LINK_VERSION;
    ih.scan = [this](std::vector<WifiNet>* nets) {
        for (const auto& l : net_.scan()) nets->push_back({l.ssid, l.signal, l.security != "open"});
        return true;
    };
    ih.join = [this](const std::string& ssid, const std::string& pass, std::string* url, std::string* why) {
        return net_.join(ssid, pass, url, why);
    };
    improv_ = std::make_unique<Improv>(ih);
    ble_ = std::make_unique<BlePeripheral>(improv_->gatt());
    Improv* improv = improv_.get();
    ble_->on_connection = [improv](bool up) { improv->on_connection(up); };
    ble_->on_heard = [improv] { improv->on_heard(); };
    if (const char* t = getenv("SL_IMPROV_TIMES")) improv_->set_times(t);   // NOLINT(concurrency-mt-unsafe): at start
    ble_->off_if_left_on();
    improv_->start(ble_.get());
}
