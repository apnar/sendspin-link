// Improv Wi-Fi over Bluetooth LE: see improv.h.  A port of echo-dot-assist's hassmic/improv.c (MIT), whose header
// explains each rule and the review that led to it; the comments here say where this one differs.
#include "improv.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>

namespace {

enum { E_NONE, E_INVALID_RPC, E_UNKNOWN_RPC, E_UNABLE_TO_CONNECT, E_NOT_AUTHORIZED, E_BAD_HOSTNAME, E_UNKNOWN = 0xff };
enum { CMD_WIFI = 1, CMD_IDENTIFY, CMD_INFO, CMD_SCAN };
enum { C_STATE, C_ERROR, C_RPC, C_RESULT, C_CAPS };
constexpr uint8_t CAPS = 0x07;                  // identify, device info, Wi-Fi scan (no host name: the page sets it)
constexpr int IDENT_OWN_SECS = 10;              // identify at most this often in any case (the ring's own time)
constexpr int SETTLE_SECS = 5;                  // a carrier this soon after a failed switch is still that switch's
constexpr size_t MAX_PACKET = 3 + 255;

// 00467768-6228-2272-4663-27747826800x, least significant octet first
#define IMPROV_UUID(x) {x, 0x80, 0x26, 0x78, 0x74, 0x27, 0x63, 0x46, 0x72, 0x22, 0x28, 0x62, 0x68, 0x77, 0x46, 0x00}
const uint8_t SERVICE[16] = IMPROV_UUID(0x00);

std::vector<GattChar> characteristics() {
    return {{IMPROV_UUID(0x01), GattServer::READ | GattServer::NOTIFY},      // current state
            {IMPROV_UUID(0x02), GattServer::READ | GattServer::NOTIFY},      // error state
            {IMPROV_UUID(0x03), GattServer::WRITE | GattServer::WRITE_NR},   // RPC command
            {IMPROV_UUID(0x04), GattServer::READ | GattServer::NOTIFY},      // RPC result
            {IMPROV_UUID(0x05), GattServer::READ}};                          // capabilities
}

int64_t mono_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
int64_t mono() { return mono_ms() / 1000; }

uint8_t sum(const std::string& s, size_t n) {
    unsigned v = 0;
    for (size_t i = 0; i < n; i++) v += static_cast<uint8_t>(s[i]);
    return static_cast<uint8_t>(v);
}

}  // namespace

// The strings of a whole packet (command, length, data, checksum): each a length and its bytes, at most max; -1 if
// they do not fill the data exactly
int Improv::parse_strings(const std::string& p, std::vector<std::string>* out, int max) {
    out->clear();
    if (p.size() < 3) return -1;
    size_t i = 2;
    const size_t end = p.size() - 1;
    while (i < end) {
        const size_t l = static_cast<uint8_t>(p[i]);
        if (static_cast<int>(out->size()) == max || i + 1 + l > end) return -1;
        out->push_back(p.substr(i + 1, l));
        i += 1 + l;
    }
    return i == end ? static_cast<int>(out->size()) : -1;
}

Improv::Improv(ImprovHooks h) : h_(std::move(h)), gatt_(SERVICE, characteristics()) {
    gatt_.read = [this](int c) { return on_read(c); };
    gatt_.write = [this](int c, const std::string& v) { on_write(c, v); };
}

Improv::~Improv() { stop(); }

void Improv::start(BleIface* ble) {
    ble_ = ble;
    run_.store(true);
    thread_ = std::thread([this] { worker(); });
}

void Improv::stop() {
    if (!run_.exchange(false)) return;
    { std::lock_guard<std::mutex> l(mu_); cv_.notify_all(); }
    thread_.join();
    if (radio_ && ble_) ble_->down();
    radio_ = false;
    ring_.store(0);
}

void Improv::set_times(const std::string& t) {
    std::lock_guard<std::mutex> l(mu_);
    std::sscanf(t.c_str(), "%d %d %d %d %d %d %d %d %d", &OFFLINE_OOBE, &OFFLINE_LOST, &AUTH_SECS, &PROVISIONED_SECS,
                &ONLINE_SECS, &WAIT_SECS, &IDENT_SECS, &LINK_SECS, &HELD_SECS);
}

// ------------------------------------------------------------------ packets (mu_ held)

void Improv::set_state(int s) {
    if (s == st_) return;
    st_ = s;
    if (ble_) ble_->notify(C_STATE);
}

void Improv::set_error(int e) {
    if (e == err_ && e == E_NONE) return;   // an error again is told again: a client waits for each answer
    err_ = e;
    if (ble_) ble_->notify(C_ERROR);
}

void Improv::set_result(int cmd, const std::vector<std::string>& strings) {
    std::string r(2, '\0');
    for (const auto& s : strings) {
        if (s.size() > 255 || r.size() - 2 + 1 + s.size() > 255) break;
        r.push_back(static_cast<char>(s.size()));
        r += s;
    }
    r[0] = static_cast<char>(cmd);
    r[1] = static_cast<char>(r.size() - 2);
    r.push_back(static_cast<char>(sum(r, r.size())));
    result_ = r;
    if (ble_) ble_->notify(C_RESULT);
}

// Whether a switch or a scan may be asked for now: not set up and advertising for that, or set up, advertising for a
// lost network, and the button pressed for it less than AUTH_SECS ago.  Nothing else decides it
bool Improv::may(int64_t now) {
    if (mode_ == M_OOBE) return !h_.set_up();
    return mode_ == M_LOST && auth_until_ && now < auth_until_;
}

// The state a phone is shown follows from the facts; the ring and the page's status follow from it
void Improv::show(int64_t now) {
    const bool here = connected_ && !ended_;
    set_state(joining_ ? ST_PROVISIONING : provisioned_ ? ST_PROVISIONED : may(now) ? ST_AUTHORIZED : ST_AUTH_REQUIRED);
    waits_ = here && mode_ == M_LOST && st_ == ST_AUTH_REQUIRED;
    ring_.store(mode_ == M_OFF ? 0 : waits_ ? 2 : 1);
    status_.store(mode_ == M_OFF ? 0 : joining_ ? 6 : provisioned_ ? 7 : waits_ ? 4 : here ? (st_ == ST_AUTHORIZED ? 5 : 3)
                                                                                         : mode_ == M_OOBE ? 1 : 2);
}

// Home Assistant (or a password) took the Link on while it advertised as not set up, and nothing of that setup is left
bool Improv::stale() { return mode_ == M_OOBE && h_.set_up() && !joining_ && !provisioned_; }

// Flags, the service, its data (state, capabilities); the name in the scan response
void Improv::advertise() {
    if (!ble_) return;
    if (mode_ == M_OFF) { ble_->advertise("", ""); return; }
    if (!radio_) return;
    // the controller cannot advertise while a phone holds the link (it refuses, "invalid parameters"): the data is
    // brought up to date as the link ends, when advertising resumes
    if (connected_) return;
    static const uint8_t head[] = {2, 0x01, 0x06, 17, 0x07, 0x00, 0x80, 0x26, 0x78, 0x74, 0x27, 0x63, 0x46, 0x72,
                                   0x22, 0x28, 0x62, 0x68, 0x77, 0x46, 0x00};
    std::string a(reinterpret_cast<const char*>(head), sizeof head);
    const uint8_t data[] = {9, 0x16, 0x77, 0x46, static_cast<uint8_t>(st_), CAPS, 0, 0, 0, 0};
    a.append(reinterpret_cast<const char*>(data), sizeof data);
    std::string name = h_.name;
    const bool cut = name.size() > 29;
    if (cut) {
        size_t k = 29;
        while (k && (static_cast<uint8_t>(name[k]) & 0xc0) == 0x80) k--;   // not inside a UTF-8 character
        name.resize(k);
    }
    std::string r(1, static_cast<char>(name.size() + 1));
    r.push_back(cut ? 0x08 : 0x09);
    r += name;
    last_adv_st_ = st_;
    // refused for good (the controller went away): the radio is to be brought up again, and advertised then
    if (!ble_->advertise(a, r)) {
        std::fprintf(stderr, "improv: Bluetooth stopped answering: bringing it up again\n");
        radio_ = false;
        radio_retry_ = mono() + 10;
        last_adv_st_ = -1;
    }
}

void Improv::end_link() {
    ended_ = true;
    if (ble_) ble_->drop();
}

// ------------------------------------------------------------------ GATT (the link's thread)

std::string Improv::on_read(int chr) {
    std::lock_guard<std::mutex> l(mu_);
    switch (chr) {
        case -1: return h_.name;
        case C_STATE: return std::string(1, static_cast<char>(st_));
        case C_ERROR: return std::string(1, static_cast<char>(err_));
        case C_CAPS: return std::string(1, static_cast<char>(CAPS));
        case C_RESULT: return result_;
        default: return "";
    }
}

// An RPC packet, possibly in pieces (20 bytes each at the default MTU): put together until its length is there
void Improv::on_write(int chr, const std::string& v) {
    if (chr != C_RPC) return;
    std::lock_guard<std::mutex> l(mu_);
    const int64_t t = mono_ms();
    // a packet's pieces come back to back: a piece left alone for 2 s was a stray write, not the start of this one
    if (!rx_.empty() && t - rx_at_ms_ > 2000) rx_.clear();
    rx_at_ms_ = t;
    if (rx_.size() + v.size() > MAX_PACKET) rx_.clear();   // longer than any packet: what came before was garbage
    if (v.size() <= MAX_PACKET) rx_ += v;
    if (rx_.size() < 3 || rx_.size() < static_cast<uint8_t>(rx_[1]) + 3u) return;
    const size_t len = static_cast<uint8_t>(rx_[1]) + 3u;
    if (rx_.size() > len || static_cast<uint8_t>(rx_[len - 1]) != sum(rx_, len - 1)) set_error(E_INVALID_RPC);
    else if (ended_ || mode_ == M_OFF) {}                  // a link we are ending: nothing of its is taken
    else if (!cmd_.empty()) set_error(E_UNKNOWN);           // the one before is still being handled
    else { cmd_ = rx_.substr(0, len); cv_.notify_one(); }
    rx_.clear();
}

void Improv::on_heard() {
    std::lock_guard<std::mutex> l(mu_);
    heard_at_ = mono();
}

void Improv::on_connection(bool up) {
    std::lock_guard<std::mutex> l(mu_);
    const int64_t now = mono();
    // a phone starts with no error (one left from a failed switch made the Home Assistant app give up), unless a
    // switch runs: a phone that dropped during it and comes back is to hear how it ends
    connected_ = up;
    rx_.clear();
    ended_ = false;
    if (up) connected_at_ = now;
    // a result is the phone's that asked for it: the next one does not read the last network list or address (one
    // that dropped during a switch and comes back is to hear how it ends)
    if (up && !joining_) result_.clear();
    wait_since_ = 0;
    heard_at_ = now;
    if (up && !joining_) err_ = E_NONE;
    if (!up && mode_ != M_OFF) advertise();   // what changed while the phone was here
    std::fprintf(stderr, "improv: %s\n", up ? "a phone connected" : "the phone left");
    if (up && mode_ == M_OFF) { std::fprintf(stderr, "improv: ...while nothing is advertised: ended\n"); end_link(); }
    else if (up && stale()) { std::fprintf(stderr, "improv: ...to a Link that was set up meanwhile: ended\n"); end_link(); }
    show(now);
    cv_.notify_one();
}

// ------------------------------------------------------------------ commands (worker)

void Improv::command(const std::string& p, int64_t now, Ask* a) {
    std::vector<std::string> s;
    const int k = parse_strings(p, &s, 8);
    a->kind = A_NONE;
    if (ended_ || mode_ == M_OFF) return;
    if (k < 0) { set_error(E_INVALID_RPC); return; }
    set_error(E_NONE);
    switch (static_cast<uint8_t>(p[0])) {
        case CMD_WIFI:
            if (k != 2) { set_error(E_INVALID_RPC); return; }
            if (!may(now)) { set_error(E_NOT_AUTHORIZED); return; }
            if (joining_) { set_error(E_UNKNOWN); return; }
            if (s[0].empty() || s[1].find('\0') != std::string::npos) { set_error(E_UNABLE_TO_CONNECT); return; }
            a->kind = A_JOIN;
            a->ssid = s[0];
            a->pass = s[1];
            break;
        case CMD_IDENTIFY: {
            const int gap = h_.set_up() && !may(now) ? IDENT_SECS : IDENT_OWN_SECS;
            if (ident_at_ && now - ident_at_ < gap) break;   // answered as done, nothing shown
            ident_at_ = now;
            a->kind = A_IDENTIFY;
            break;
        }
        case CMD_INFO:
            set_result(CMD_INFO, {"sendspin-link", h_.version, "Echo Link", h_.name});
            break;
        case CMD_SCAN:
            // refused: the error, and an empty list (py-improv-ble-client waits for a result, not for an error)
            if (!may(now)) { set_error(joining_ ? E_UNKNOWN : E_NOT_AUTHORIZED); set_result(CMD_SCAN, {}); return; }
            if (scanning_) break;
            a->kind = A_SCAN;
            a->paid = mode_ == M_LOST;
            break;
        default:
            set_error(E_UNKNOWN_RPC);
    }
}

// The networks into one result (the client takes one: py-improv-ble-client's ScanWifiRes): SSID, RSSI, whether a
// password is needed, strongest first, as many as fit in the packet and in one notification at the link's MTU
void Improv::answer_scan(const std::vector<WifiNet>& nets) {
    const unsigned mtu = gatt_.mtu();
    size_t room = std::min<size_t>(255, mtu > 9 ? mtu - 9 : 0);   // ATT 3, packet 3: what is left for strings
    std::vector<std::string> s;
    last_scan_.clear();
    for (const auto& n : nets) {
        last_scan_.push_back(n.ssid);
        const std::string rssi = std::to_string(n.signal), auth = n.secured ? "YES" : "NO";
        const size_t need = 3 + n.ssid.size() + rssi.size() + auth.size();
        if (need > room || n.ssid.size() > 32) continue;
        room -= need;
        s.push_back(n.ssid);
        s.push_back(rssi);
        s.push_back(auth);
    }
    set_result(CMD_SCAN, s);
}

bool Improv::authorize() {
    std::lock_guard<std::mutex> l(mu_);
    const int64_t now = mono();
    show(now);
    // only the press somebody was asked for: a phone connected, served, shown "authorization required", and the
    // ring showing that wait; never a press with no phone there, which is the music's
    if (!waits_) return false;
    auth_until_ = now + AUTH_SECS;
    press_at_ = now;
    press_fails_ = 0;
    on_ms_ = 0;
    show(now);
    std::fprintf(stderr, "improv: authorized for %d s\n", AUTH_SECS);
    authorized_.store(true);
    cv_.notify_one();
    return true;
}

std::string Improv::status() {
    switch (status_.load()) {
        case 1: return "offering the setup (not set up: open to any phone)";
        case 2: return "offering the setup (no network: a phone needs the action button)";
        case 3: return "a phone is connected";
        case 4: return "a phone waits for the action button";
        case 5: return "a phone is connected and authorized";
        case 6: return "joining the network a phone sent";
        case 7: return "on the network a phone sent";
        default: return "off";
    }
}

void Improv::worker() {
    int64_t offline_since = mono(), tick = mono_ms();
    bool was_on = false, was_oobe = !h_.set_up();
    std::unique_lock<std::mutex> l(mu_);
    while (run_.load()) {
        if (cmd_.empty()) cv_.wait_for(l, std::chrono::seconds(1));
        if (!run_.load()) break;
        int64_t now = mono();
        if (!cmd_.empty()) {
            // cmd_ stays set while the network or the ring is asked without mu_: the next command hears "busy"
            Ask a;
            command(cmd_, now, &a);
            if (a.kind == A_JOIN) {
                joining_ = true;
                provisioned_ = false;
                settle_until_ = 0;
                show(now);
                advertise();
            }
            if (a.kind == A_SCAN) scanning_ = true;
            if (a.kind == A_IDENTIFY) identify_.store(true);
            if (a.kind == A_JOIN || a.kind == A_SCAN) {
                std::vector<WifiNet> nets;
                std::string url, why, ssid = a.ssid;
                // a name typed on a phone may end in a space its keyboard added: spaces at either end go, unless a
                // network of exactly that name was in the last scan (hassmic, from a real case)
                if (a.kind == A_JOIN) {
                    std::string t = ssid;
                    while (!t.empty() && t.back() == ' ') t.pop_back();
                    while (!t.empty() && t.front() == ' ') t.erase(0, 1);
                    if (!t.empty() && t != ssid && std::find(last_scan_.begin(), last_scan_.end(), ssid) == last_scan_.end()) {
                        std::fprintf(stderr, "improv: the network name came with spaces at an end, taken without\n");
                        ssid = t;
                    }
                }
                const int64_t call_at = mono_ms();
                l.unlock();
                bool ok = a.kind == A_SCAN ? (h_.scan && h_.scan(&nets)) : (h_.join && h_.join(ssid, a.pass, &url, &why));
                std::fill(a.pass.begin(), a.pass.end(), '\0');
                l.lock();
                now = mono();
                // the time the switch or scan took is not time on a network for the timers below (the time before
                // it is): a switch that took longer than ONLINE_SECS would end the link on this same pass, before
                // the phone hears how it went
                tick += mono_ms() - call_at;
                if (a.kind == A_JOIN) {
                    joining_ = false;
                    if (ok) {
                        std::fprintf(stderr, "improv: on the network, the settings page at %s\n", url.c_str());
                        // the button's time is spent on it: another switch needs another press
                        provisioned_ = true;
                        provisioned_at_ = now;
                        on_ms_ = 0;
                        auth_until_ = 0;
                        show(now);
                        set_result(CMD_WIFI, url.empty() ? std::vector<std::string>{} : std::vector<std::string>{url});
                    } else {
                        std::fprintf(stderr, "improv: the network switch failed (%s)\n", why.c_str());
                        set_error(E_UNABLE_TO_CONNECT);
                        // another try needs no second press (Improv: the authorization timeout restarts), but one
                        // press is good for PRESS_FAILS failures within PRESS_SECS: whoever holds the link after
                        // the owner's phone cannot keep the Link switching networks on it for good
                        if (mode_ == M_LOST && auth_until_) {
                            if (++press_fails_ >= PRESS_FAILS || now >= press_at_ + PRESS_SECS) {
                                auth_until_ = 0;
                                std::fprintf(stderr, "improv: %d failed switches on one press: another press needed\n", press_fails_);
                            } else {
                                auth_until_ = std::min(now + AUTH_SECS, press_at_ + PRESS_SECS);
                            }
                        }
                        on_ms_ = 0;
                        settle_until_ = now + SETTLE_SECS;
                        show(now);
                    }
                } else {
                    scanning_ = false;
                    if (!ok) { set_error(E_UNKNOWN); set_result(CMD_SCAN, {}); }
                    else if (!(mode_ == M_OOBE && h_.set_up())) {   // set up meanwhile: the list is nobody's
                        answer_scan(nets);
                        if (a.paid) on_ms_ = 0;
                    }
                }
            }
            cmd_.clear();
        }

        // The network, as far as it is one: not the carrier of a switch that just failed until it was seen gone
        const bool really_on = h_.online();
        bool on = really_on;
        if (settle_until_) {
            if (!on || now >= settle_until_) settle_until_ = 0;
            else on = false;
        }
        if (on) offline_since = 0;
        else if (!offline_since) offline_since = now;
        const bool oobe = !h_.set_up();
        if (was_oobe && !oobe && offline_since) offline_since = now;   // OFFLINE_LOST counts as a Link that is set up
        was_oobe = oobe;
        const int64_t t = mono_ms();
        const int64_t d = t - tick < 1000 ? t - tick : 1000;
        if (on) on_ms_ += was_on ? t - tick : d;   // time on a network, all its returns together
        // and all the time on one while something is held, settling or not: failed switches, each of which starts
        // a settling, cannot keep it from counting
        if (really_on && mode_ != M_OFF) held_on_ms_ += d;
        was_on = on;
        tick = t;
        if (provisioned_ && now - provisioned_at_ >= PROVISIONED_SECS) {
            provisioned_ = false;
            if (connected_ && !ended_) {
                std::fprintf(stderr, "improv: on the network for %d s and the phone is still connected: ended\n", PROVISIONED_SECS);
                end_link();
            }
        }
        bool here = connected_ && !ended_;
        if (stale() && here) {
            std::fprintf(stderr, "improv: the Link was set up with a phone still connected: ended\n");
            end_link();
            here = false;
        }
        // What is to be advertised: by the network alone while nobody is here and nothing runs; else what runs is
        // kept in the mode it began in, until ONLINE_SECS on a network
        const bool enabled = !h_.enabled || h_.enabled();
        const bool held = mode_ != M_OFF && (here || joining_ || scanning_ || provisioned_);
        int want;
        bool let_go = false;
        if (!enabled) want = M_OFF;
        else if (!on && !oobe && now - offline_since >= OFFLINE_LOST) want = M_LOST;
        else if (!on && oobe && now - offline_since >= OFFLINE_OOBE) want = M_OOBE;
        else want = M_OFF;
        if (held && enabled) {
            want = mode_;
            // on a network: let go ONLINE_SECS after the last thing done, HELD_SECS in all (failed switches, which
            // give another ONLINE_SECS each, cannot keep the radio on for good); never during a switch or a scan
            if (!joining_ && !scanning_ && ((on && on_ms_ >= ONLINE_SECS * 1000LL) || held_on_ms_ >= HELD_SECS * 1000LL)) {
                want = M_OFF;
                let_go = here;
            }
        }
        // the radio: on before anything is advertised (not ours: the driver's first load takes a moment)
        if (want != M_OFF && !radio_) {
            if (now < radio_retry_) want = M_OFF;
            else {
                l.unlock();
                const bool ok = ble_ && ble_->up();
                l.lock();
                radio_ = ok;
                if (!ok) { radio_retry_ = now + 60; want = M_OFF; }
                else last_adv_st_ = -1;   // (again after a failure: advertised below even if the mode is the same)
            }
        }
        // the controller, now and then while the radio is meant to be on: one that went away or hung is noticed
        // even when nothing is to be advertised (the setup would be shown offered with a dead radio)
        if (radio_ && ble_ && now >= radio_check_) {
            radio_check_ = now + RADIO_CHECK_SECS;
            l.unlock();
            const bool ok = ble_->healthy();
            l.lock();
            if (!ok && radio_) {
                std::fprintf(stderr, "improv: Bluetooth stopped answering: bringing it up again\n");
                radio_ = false;
                radio_retry_ = now + 10;
                last_adv_st_ = -1;
            }
        }
        if (want != mode_) {
            if (let_go) std::fprintf(stderr, "improv: on a network for %d s with the phone still connected: ended\n", ONLINE_SECS);
            std::fprintf(stderr, "improv: %s\n", want == M_OOBE ? "not set up and no network: advertising, open to any phone"
                                                 : want == M_OFF ? "advertising stopped"
                                                                 : "no network for a while: advertising, a phone needs the action button");
            if (mode_ == M_OFF || want == M_OFF) err_ = E_NONE;
            if (mode_ == M_OFF) on_ms_ = held_on_ms_ = 0;
            mode_ = want;
            if (mode_ != M_LOST) auth_until_ = 0;
            if (mode_ == M_OFF) provisioned_ = false;
            show(now);
            advertise();   // (M_OFF: the data taken away before the link is ended below)
        }
        if (connected_ && (mode_ == M_OFF || ended_)) end_link();
        if (mode_ == M_OFF && radio_ && !connected_) {
            l.unlock();
            if (ble_) ble_->down();
            l.lock();
            radio_ = false;
        }
        // set up, and the phone has no authorization nor anything under way: ended after WAIT_SECS without a word
        if (mode_ == M_LOST && connected_ && !ended_ && !may(now) && !joining_ && !scanning_ && !provisioned_) {
            if (!wait_since_) wait_since_ = now;
            else if (now - std::max(heard_at_, wait_since_) >= WAIT_SECS) {
                std::fprintf(stderr, "improv: nothing from the phone for %d s and no press for it: ended\n", WAIT_SECS);
                end_link();
            } else if (now - connected_at_ >= LINK_SECS) {
                std::fprintf(stderr, "improv: a phone connected %d s without a press for it: ended\n", LINK_SECS);
                end_link();
            }
        } else {
            wait_since_ = 0;
        }
        show(now);   // the button's time running out
        if (mode_ != M_OFF && st_ != last_adv_st_) advertise();   // the state is in the advertising too
    }
}
