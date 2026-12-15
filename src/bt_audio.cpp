// Bluetooth audio: see bt_audio.h
#include "bt_audio.h"

#include "pcm_io.h"
#include "player_glue.h"
#include "util/clock.h"
#include "util/fs.h"
#include "util/log.h"
#include "util/text.h"

#ifdef __linux__

#include <poll.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <sstream>

namespace {

// <bluetooth/bluetooth.h> and <bluetooth/l2cap.h>, which the toolchain lacks
constexpr int AF_BT = 31, BTPROTO_L2CAP = 0, SOL_BT = 274, BT_SECURITY = 4, SOL_L2CAP = 6, L2CAP_OPTIONS = 1;
struct sockaddr_l2 { sa_family_t family; unsigned short psm; uint8_t bdaddr[6]; unsigned short cid; uint8_t bdaddr_type; };
struct bt_security { uint8_t level, key_size; };
struct l2cap_options { uint16_t omtu, imtu, flush_to; uint8_t mode, fcs, max_tx; uint16_t txwin_size; };
constexpr int PSM_SDP = 1, PSM_AVCTP = 23, PSM_AVDTP = 25;
constexpr uint16_t MEDIA_MTU = 1691;               // (BlueZ's for A2DP: two 3-DH5 packets)
constexpr int64_t STREAM_GAP_MS = 1500;            // audio this recent: the phone streams

std::string addr_text(const uint8_t a[6]) {
    char b[18];
    std::snprintf(b, sizeof b, "%02X:%02X:%02X:%02X:%02X:%02X", a[5], a[4], a[3], a[2], a[1], a[0]);
    return b;
}

int hex_digit(char c) {
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

// "AA:BB:CC:DD:EE:FF" (most significant first) into the kernel's order (least significant first)
bool addr_parse(const std::string& s, uint8_t a[6]) {
    if (s.size() != 17) return false;
    for (int i = 0; i < 6; i++) {
        const int hi = hex_digit(s[3 * i]), lo = hex_digit(s[3 * i + 1]);
        if (hi < 0 || lo < 0 || (i < 5 && s[3 * i + 2] != ':')) return false;
        a[5 - i] = static_cast<uint8_t>(hi << 4 | lo);
    }
    return true;
}

std::string hex(const uint8_t* p, size_t n) {
    static const char* d = "0123456789abcdef";
    std::string s;
    for (size_t i = 0; i < n; i++) {
        s += d[p[i] >> 4];
        s += d[p[i] & 15];
    }
    return s;
}

bool unhex(const std::string& s, uint8_t* out, size_t n) {
    if (s.size() != 2 * n) return false;
    for (size_t i = 0; i < n; i++) {
        const int hi = hex_digit(s[2 * i]), lo = hex_digit(s[2 * i + 1]);
        if (hi < 0 || lo < 0) return false;
        out[i] = static_cast<uint8_t>(hi << 4 | lo);
    }
    return true;
}

// A name for the log and the page: printable, short
std::string clean_name(const std::string& s) {
    std::string o;
    for (unsigned char c : s)
        if (c >= 0x20 && c != 0x7f && o.size() < 64) o += static_cast<char>(c);
    return o;
}

int listen_l2cap(int psm, uint8_t security, uint16_t imtu) {
    int fd = ::socket(AF_BT, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, BTPROTO_L2CAP);
    if (fd < 0) return -1;
    sockaddr_l2 sa{};
    sa.family = AF_BT;
    sa.psm = static_cast<unsigned short>(psm);       // (little-endian, as the CPU's)
    bt_security sec{security, 0};
    l2cap_options o{};
    socklen_t ol = sizeof o;
    bool ok = ::bind(fd, reinterpret_cast<sockaddr*>(&sa), sizeof sa) == 0 &&
              ::setsockopt(fd, SOL_BT, BT_SECURITY, &sec, sizeof sec) == 0;
    if (ok && imtu && ::getsockopt(fd, SOL_L2CAP, L2CAP_OPTIONS, &o, &ol) == 0) {
        o.imtu = imtu;
        if (::setsockopt(fd, SOL_L2CAP, L2CAP_OPTIONS, &o, sizeof o) != 0)
            LOGW("bt-audio", "PSM %d: receive MTU not set (%s)", psm, sl::log::err().c_str());
    }
    ok = ok && ::listen(fd, 4) == 0;
    if (!ok) {
        LOGW("bt-audio", "PSM %d: no socket (%s)", psm, sl::log::err().c_str());
        ::close(fd);
        return -1;
    }
    return fd;
}

}  // namespace

BtAudio::BtAudio(BtRadio& radio, std::string paired_path, Hooks hooks)
    : radio_(radio), path_(std::move(paired_path)), hooks_(std::move(hooks)) {
    load_paired();
    // (set before the radio is first wanted: its thread reads them)
    BtRadio::Hooks h;
    h.new_link_key = [this](const BtRadio::LinkKey& k, bool store) {
        std::lock_guard<std::mutex> l(mu_);
        const std::string a = addr_text(k.addr);
        if (!store) {   // (a key the phone does not keep: nothing to remember)
            LOGI("bt-audio", "%s paired for this connection only", a.c_str());
            return;
        }
        keys_.erase(std::remove_if(keys_.begin(), keys_.end(),
                                   [&](const BtRadio::LinkKey& o) { return addr_text(o.addr) == a; }),
                    keys_.end());
        keys_.push_back(k);
        save_paired();
        radio_.set_audio(name_, keys_);              // (the kernel has it already: for the next configure)
        LOGI("bt-audio", "paired with %s (%s)", a.c_str(), names_[a].empty() ? "no name yet" : names_[a].c_str());
        // the first phone to pair closes the window
        if (pair_until_ms_) {
            pair_until_ms_ = 1;                          // (tick() closes it)
        }
    };
    h.connected = [this](const uint8_t a[6], const std::string& nm) {
        std::lock_guard<std::mutex> l(mu_);
        const std::string s = addr_text(a);
        const bool known = std::any_of(keys_.begin(), keys_.end(), [&](const BtRadio::LinkKey& k) { return addr_text(k.addr) == s; });
        if (!nm.empty() && (known || pair_until_ms_ > sl::mono_ms())) {   // (strangers' names not kept)
            const std::string c = clean_name(nm);
            if (names_[s] != c) {
                names_[s] = c;
                if (known) save_paired();
            }
        }
        LOGI("bt-audio", "%s connected (%s)", s.c_str(), names_[s].empty() ? "no name" : names_[s].c_str());
    };
    h.disconnected = [](const uint8_t a[6]) { LOGI("bt-audio", "%s disconnected", addr_text(a).c_str()); };
    h.auth_failed = [](const uint8_t a[6], uint8_t status) {
        LOGI("bt-audio", "%s: pairing or authentication failed (0x%02x)", addr_text(a).c_str(), status);
    };
    h.confirm = [this](const uint8_t*) {
        std::lock_guard<std::mutex> l(mu_);
        return pair_until_ms_ > sl::mono_ms();
    };
    radio_.set_hooks(h);
}

BtAudio::~BtAudio() { stop(); }

void BtAudio::load_paired() {
    // one line a phone: address, key type, link key (hex), PIN length, name (the rest of the line)
    std::string text;
    if (!sl::fs::read_all(path_, &text, 1 << 16)) return;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream ls(line);
        std::string addr, key;
        unsigned kt = 0, pin = 0;
        if (!(ls >> addr >> kt >> key >> pin)) continue;
        std::string name;
        std::getline(ls, name);
        BtRadio::LinkKey k;
        if (!addr_parse(addr, k.addr) || !unhex(key, k.val, 16) || kt > 8 || pin > 16) continue;
        k.key_type = static_cast<uint8_t>(kt);
        k.pin_len = static_cast<uint8_t>(pin);
        keys_.push_back(k);
        names_[addr] = clean_name(sl::trim(name));
    }
}

void BtAudio::save_paired() {
    std::string out;
    for (const auto& k : keys_) {
        const std::string a = addr_text(k.addr);
        char b[96];
        std::snprintf(b, sizeof b, "%s %u %s %u ", a.c_str(), k.key_type, hex(k.val, 16).c_str(), k.pin_len);
        out += b + names_[a] + "\n";
    }
    if (!sl::fs::write_atomic(path_, out, 0600)) LOGW("bt-audio", "the paired phones were not saved");
}

bool BtAudio::start(const std::string& name) {
    if (run_.load()) return true;
    name_ = name;
    {
        std::lock_guard<std::mutex> l(mu_);
        radio_.set_audio(name_, keys_);
    }
    if (!radio_.want(BtRadio::AUDIO, true)) return false;
    listen_fd_[0] = listen_l2cap(PSM_SDP, 1, 0);           // BT_SECURITY_LOW (SDP: the kernel's own exception)
    listen_fd_[1] = listen_l2cap(PSM_AVDTP, 2, MEDIA_MTU); // BT_SECURITY_MEDIUM: encrypted, a link key
    listen_fd_[2] = listen_l2cap(PSM_AVCTP, 2, 0);
    if (listen_fd_[0] < 0 || listen_fd_[1] < 0) {
        for (int& fd : listen_fd_)
            if (fd >= 0) { ::close(fd); fd = -1; }
        radio_.want(BtRadio::AUDIO, false);
        return false;
    }
    wake_fd_ = ::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    run_.store(true);
    io_thread_ = std::thread([this] { run(); });
    feed_thread_ = std::thread([this] { feed(); });
    LOGI("bt-audio", "on as \"%s\", %zu phone%s paired", name_.c_str(), keys_.size(), keys_.size() == 1 ? "" : "s");
    return true;
}

void BtAudio::stop() {
    if (!run_.exchange(false)) return;
    uint64_t one = 1;
    if (::write(wake_fd_, &one, sizeof one) < 0) {}
    fifo_cv_.notify_all();
    io_thread_.join();
    feed_thread_.join();
    {
        std::lock_guard<std::mutex> l(mu_);
        for (size_t i = conns_.size(); i-- > 0;) close_conn(i);
        pair_until_ms_ = 0;
    }
    for (int& fd : listen_fd_)
        if (fd >= 0) { ::close(fd); fd = -1; }
    if (wake_fd_ >= 0) ::close(wake_fd_);
    wake_fd_ = -1;
    radio_.want(BtRadio::AUDIO, false);
    LOGI("bt-audio", "off");
}

bool BtAudio::allowed(const uint8_t addr[6]) {
    if (pair_until_ms_ > sl::mono_ms()) return true;
    for (const auto& k : keys_)
        if (std::memcmp(k.addr, addr, 6) == 0) return true;
    return false;
}

bool BtAudio::pair(int seconds) {
    if (!run_.load()) return false;
    if (!radio_.set_pairable(seconds)) return false;
    std::lock_guard<std::mutex> l(mu_);
    pair_until_ms_ = seconds > 0 ? sl::mono_ms() + seconds * 1000LL : 0;
    LOGI("bt-audio", seconds > 0 ? "pairing open for %d s" : "pairing closed", seconds);
    return true;
}

bool BtAudio::forget(const std::string& addr) {
    uint8_t a[6];
    if (!addr_parse(addr, a)) return false;
    {
        std::lock_guard<std::mutex> l(mu_);
        const size_t before = keys_.size();
        keys_.erase(std::remove_if(keys_.begin(), keys_.end(),
                                   [&](const BtRadio::LinkKey& k) { return std::memcmp(k.addr, a, 6) == 0; }),
                    keys_.end());
        if (keys_.size() == before) return false;
        names_.erase(addr_text(a));
        save_paired();
        radio_.set_audio(name_, keys_);
    }
    if (run_.load()) radio_.unpair(a);                 // the kernel's key gone, and the link if up
    LOGI("bt-audio", "forgot %s", addr_text(a).c_str());
    return true;
}

bool BtAudio::streaming() const {
    return run_.load() && started_.load() && sl::mono_ms() - last_audio_ms_.load() < STREAM_GAP_MS;
}

bool BtAudio::pairing() const {
    std::lock_guard<std::mutex> l(mu_);
    return pair_until_ms_ > sl::mono_ms();
}

void BtAudio::send_on(int fd, const std::string& msg) {
    if (fd >= 0 && !msg.empty() && ::send(fd, msg.data(), msg.size(), MSG_NOSIGNAL | MSG_DONTWAIT) < 0)
        LOGD("bt-audio", "send: %s", sl::log::err().c_str());
}

void BtAudio::key(Avrcp::Key k) {
    std::lock_guard<std::mutex> l(mu_);
    const int fd = avctp_fd_.load();
    if (fd < 0) return;
    send_on(fd, avrcp_.key(k, false));
    send_on(fd, avrcp_.key(k, true));
}

void BtAudio::set_volume(int pct) {
    std::lock_guard<std::mutex> l(mu_);
    link_pct_ = std::clamp(pct, 0, 100);
    if (pct == last_pct_) return;                      // (the phone's own, coming back)
    last_pct_ = -1;
    const auto v = static_cast<uint8_t>(std::lround(std::clamp(pct, 0, 100) * 127 / 100.0));
    send_on(avctp_fd_.load(), avrcp_.volume_changed(v));
}

BtAudio::Status BtAudio::status() const {
    Status s;
    std::lock_guard<std::mutex> l(mu_);
    s.on = run_.load();
    const int64_t now = sl::mono_ms();
    s.pairing_left = pair_until_ms_ > now ? static_cast<int>((pair_until_ms_ - now + 999) / 1000) : 0;
    if (!s.on) s.state = "off";
    else if (streaming()) s.state = "playing";
    else if (sig_fd_.load() >= 0) s.state = "connected";
    else if (s.pairing_left) s.state = "pairing";
    else s.state = "ready";
    if (sig_fd_.load() >= 0) {
        auto it = names_.find(peer_);
        s.device = it != names_.end() && !it->second.empty() ? it->second : peer_;
        s.codec = avdtp_.describe();
    }
    for (const auto& k : keys_) {
        const std::string a = addr_text(k.addr);
        auto it = names_.find(a);
        s.paired.push_back({a, it != names_.end() ? it->second : ""});
    }
    s.underruns = underruns_.load();
    return s;
}

bool BtAudio::tick() {
    if (!run_.load()) return false;
    const int64_t now = sl::mono_ms();
    bool close_window = false;
    {
        std::lock_guard<std::mutex> l(mu_);
        if (pair_until_ms_ && pair_until_ms_ <= now) {
            pair_until_ms_ = 0;
            close_window = true;
        }
    }
    if (close_window) {
        radio_.set_pairable(0);
        LOGI("bt-audio", "pairing closed");
    }
    // the radio gone or hung: brought up again (every 10 s at most)
    if (now >= next_health_ms_) {
        next_health_ms_ = now + 10000;
        if (!radio_.healthy() || !radio_.powered()) radio_.want(BtRadio::AUDIO, true);
    }
    const Status s = status();
    std::lock_guard<std::mutex> l(mu_);
    const std::string shown = s.state + "|" + s.device + "|" + std::to_string(s.paired.size()) + "|" +
                              std::to_string(s.pairing_left > 0);
    if (shown == state_shown_) return false;
    state_shown_ = shown;
    return true;
}

// The sockets' thread: accept, read, answer
void BtAudio::run() {
    uint8_t buf[4096];
    while (run_.load()) {
        std::vector<pollfd> p;
        p.push_back({wake_fd_, POLLIN, 0});
        for (int fd : listen_fd_) p.push_back({fd, POLLIN, 0});
        {
            std::lock_guard<std::mutex> l(mu_);
            for (const auto& c : conns_) p.push_back({c.fd, POLLIN, 0});
        }
        if (poll(p.data(), p.size(), 1000) <= 0) continue;
        if (p[0].revents & POLLIN) {
            uint64_t v;
            if (::read(wake_fd_, &v, sizeof v) < 0) {}
        }
        const int psms[3] = {PSM_SDP, PSM_AVDTP, PSM_AVCTP};
        for (int i = 0; i < 3; i++)
            if (p[1 + i].fd >= 0 && (p[1 + i].revents & POLLIN)) accept_on(p[1 + i].fd, psms[i]);
        for (size_t k = 4; k < p.size(); k++) {
            if (!(p[k].revents & (POLLIN | POLLHUP | POLLERR))) continue;
            const ssize_t n = ::recv(p[k].fd, buf, sizeof buf, MSG_DONTWAIT);
            std::lock_guard<std::mutex> l(mu_);
            size_t i = 0;
            while (i < conns_.size() && conns_[i].fd != p[k].fd) i++;
            if (i == conns_.size()) continue;
            if (n <= 0) {
                if (n < 0 && (errno == EAGAIN || errno == EINTR)) continue;
                close_conn(i);
                continue;
            }
            on_packet(conns_[i], buf, static_cast<size_t>(n));
        }
    }
}

void BtAudio::accept_on(int lfd, int psm) {
    sockaddr_l2 sa{};
    socklen_t sl = sizeof sa;
    const int fd = ::accept4(lfd, reinterpret_cast<sockaddr*>(&sa), &sl, SOCK_CLOEXEC | SOCK_NONBLOCK);
    if (fd < 0) return;
    Conn c;
    c.fd = fd;
    c.kind = psm;
    std::memcpy(c.addr, sa.bdaddr, 6);
    l2cap_options o{};
    socklen_t ol = sizeof o;
    if (::getsockopt(fd, SOL_L2CAP, L2CAP_OPTIONS, &o, &ol) == 0 && o.omtu) c.omtu = o.omtu;
    const std::string a = addr_text(c.addr);
    std::lock_guard<std::mutex> l(mu_);
    if (psm != PSM_SDP) {
        // a paired phone (or one pairing in the window); one phone at a time
        if (!allowed(c.addr) || (!peer_.empty() && peer_ != a)) {
            LOGI("bt-audio", "%s turned away (%s)", a.c_str(), !allowed(c.addr) ? "not paired" : "another phone streams");
            ::close(fd);
            return;
        }
        if (psm == PSM_AVDTP) {
            // the first channel is the signalling; one more once the stream is open is its media
            if (sig_fd_.load() < 0) {
                sig_fd_.store(fd);
                peer_ = a;
                avdtp_.reset();
            } else if (avdtp_.state() == AvdtpSink::State::OPEN && media_fd_.load() < 0) {
                c.media = true;
                media_fd_.store(fd);
                std::lock_guard<std::mutex> f(fifo_mu_);
                fifo_fill_ = 0;
                fifo_gen_++;
                sbc_.reset();
                seq_valid_ = false;
                LOGI("bt-audio", "%s: the stream's channel open (%s, MTU %u)", a.c_str(), avdtp_.describe().c_str(),
                     c.omtu);
            } else {
                ::close(fd);
                return;
            }
        } else {
            if (avctp_fd_.load() >= 0) {
                ::close(fd);
                return;
            }
            avctp_fd_.store(fd);
            avrcp_.reset();
            if (link_pct_ >= 0) avrcp_.set_volume(static_cast<uint8_t>(std::lround(link_pct_ * 127 / 100.0)));
            peer_ = a;
        }
    }
    conns_.push_back(c);
}

void BtAudio::close_conn(size_t i) {
    Conn c = conns_[i];
    conns_.erase(conns_.begin() + static_cast<std::ptrdiff_t>(i));
    ::close(c.fd);
    if (c.fd == media_fd_.load()) {
        media_fd_.store(-1);
        started_.store(false);
        if (avdtp_.state() != AvdtpSink::State::IDLE) avdtp_.reset();
    } else if (c.fd == sig_fd_.load()) {
        sig_fd_.store(-1);
        started_.store(false);
        avdtp_.reset();
        // the media channel goes with its signalling
        for (size_t k = 0; k < conns_.size(); k++)
            if (conns_[k].fd == media_fd_.load()) { close_conn(k); break; }
        LOGI("bt-audio", "%s: the stream ended", addr_text(c.addr).c_str());
    } else if (c.fd == avctp_fd_.load()) {
        avctp_fd_.store(-1);
    }
    if (sig_fd_.load() < 0 && avctp_fd_.load() < 0) peer_.clear();
}

void BtAudio::send_delay_report() {
    // what the phone's audio waits for here: the buffer, the output's own, the DMA and the DAC
    const int64_t ms = BUFFER_MS + OUT_AHEAD_MS + hooks_.output_latency_ms;
    send_on(sig_fd_.load(), avdtp_.delay_report(static_cast<uint16_t>(std::clamp<int64_t>(ms * 10, 0, 65535))));
}

void BtAudio::on_packet(Conn& c, const uint8_t* p, size_t n) {
    if (c.kind == PSM_SDP) {
        send_on(c.fd, sdp_.handle(p, n, c.omtu));
        return;
    }
    if (c.kind == PSM_AVCTP) {
        int vol = -1;
        send_on(c.fd, avrcp_.handle(p, n, &vol));
        if (vol >= 0) {
            const int pct = static_cast<int>(std::lround(vol * 100 / 127.0));
            last_pct_ = pct;
            if (hooks_.volume) hooks_.volume(pct);
        }
        return;
    }
    if (c.media) {
        media(p, n);
        return;
    }
    AvdtpSink::Event ev;
    send_on(c.fd, avdtp_.handle(p, n, &ev));
    switch (ev) {
        case AvdtpSink::Event::CONFIGURED:
            LOGI("bt-audio", "configured: %s%s", avdtp_.describe().c_str(),
                 avdtp_.delay_reporting() ? ", delay reporting" : "");
            send_delay_report();
            break;
        case AvdtpSink::Event::STARTED:
            started_.store(true);
            LOGI("bt-audio", "started");
            break;
        case AvdtpSink::Event::SUSPENDED:
            started_.store(false);
            LOGI("bt-audio", "suspended");
            break;
        case AvdtpSink::Event::CLOSED:
            started_.store(false);
            for (size_t k = 0; k < conns_.size(); k++)
                if (conns_[k].fd == media_fd_.load()) {
                    close_conn(k);   // (c is the signalling's, not this one: still valid)
                    break;
                }
            LOGI("bt-audio", "closed");
            break;
        default: break;
    }
}

// One media packet: its SBC frames decoded into the FIFO (on the sockets' thread, mu_ held)
void BtAudio::media(const uint8_t* p, size_t n) {
    if (avdtp_.state() != AvdtpSink::State::STREAMING) return;
    const uint8_t* frames;
    size_t len;
    uint16_t seq;
    if (!AvdtpSink::media_payload(p, n, &frames, &len, &seq)) return;
    if (seq_valid_ && static_cast<uint16_t>(seq - last_seq_) != 1)
        LOGD("bt-audio", "packets lost or out of order (%u after %u)", seq, last_seq_);
    last_seq_ = seq;
    seq_valid_ = true;
    int16_t pcm[SbcDecoder::MAX_FRAMES * 2];
    std::lock_guard<std::mutex> l(fifo_mu_);
    while (len) {
        SbcDecoder::Frame f;
        const long r = sbc_.decode(frames, len, pcm, &f);
        if (r == 0) break;
        const size_t used = r > 0 ? static_cast<size_t>(r) : f.length;
        frames += used;
        len -= used;
        if (f.rate != fifo_rate_) {
            // a new rate: the buffer starts over at it (1 s of room)
            fifo_rate_ = f.rate;
            fifo_.assign(static_cast<size_t>(f.rate) * 2, 0);
            fifo_head_ = fifo_fill_ = 0;
            fifo_gen_++;
        }
        const size_t cap = fifo_.size() / 2;
        for (int i = 0; i < f.frames; i++) {
            if (fifo_fill_ == cap) {   // (the feeder stopped taking: the oldest go)
                fifo_head_ = (fifo_head_ + 1) % cap;
                fifo_fill_--;
            }
            const size_t at = (fifo_head_ + fifo_fill_) % cap;
            fifo_[2 * at] = pcm[2 * i];
            fifo_[2 * at + 1] = pcm[2 * i + 1];
            fifo_fill_++;
        }
    }
    last_audio_ms_.store(sl::mono_ms());
    fifo_cv_.notify_one();
}

// The feeder: from the FIFO through the resampler to the output, while Bluetooth has it
void BtAudio::feed() {
#ifdef SL_LINK_HW
    set_realtime("bt-audio", 58);   // (below the output's 60: it waits on this one's writes)
#endif
    DriftResampler rs;
    std::vector<int16_t> in, out;
    uint32_t gen_out = 0, gen_fifo = UINT32_MAX, rate = 0;
    bool prebuffer = true;
    double ema = -1;
    while (run_.load()) {
        uint32_t fifo_rate, fgen;
        size_t fill;
        {
            std::unique_lock<std::mutex> l(fifo_mu_);
            fifo_cv_.wait_for(l, std::chrono::milliseconds(20), [&] { return fifo_fill_ > 0 || !run_.load(); });
            fifo_rate = fifo_rate_;
            fgen = fifo_gen_;
            fill = fifo_fill_;
        }
        if (!run_.load()) break;
        const uint32_t granted = hooks_.granted ? hooks_.granted() : 0;
        if (!granted || !fifo_rate) {
            // not ours: what arrives is dropped as it comes (kept short, so taking the output starts near now)
            std::lock_guard<std::mutex> l(fifo_mu_);
            const size_t keep = static_cast<size_t>(fifo_rate_) * BUFFER_MS / 1000;
            if (fifo_fill_ > keep) {
                const size_t cap = fifo_.size() / 2;
                fifo_head_ = (fifo_head_ + fifo_fill_ - keep) % cap;
                fifo_fill_ = keep;
            }
            prebuffer = true;
            gen_out = 0;
            continue;
        }
        if (granted != gen_out || fifo_rate != rate || fgen != gen_fifo) {
            if (!hooks_.configure(fifo_rate)) {
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
                continue;
            }
            gen_out = granted;
            rate = fifo_rate;
            gen_fifo = fgen;
            rs.reset();
            prebuffer = true;
            ema = -1;
        }
        const size_t target = static_cast<size_t>(rate) * BUFFER_MS / 1000;
        if (prebuffer) {
            if (fill < target) continue;
            prebuffer = false;
        }
        const long ahead = hooks_.buffered();
        if (ahead < 0) continue;
        if (ahead > static_cast<long>(rate) * OUT_AHEAD_MS / 1000) {
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
            continue;
        }
        // 10 ms a time; the drift: the buffer's level, smoothed over about 2 s, against its mark
        ema = ema < 0 ? static_cast<double>(fill) : ema + 0.005 * (static_cast<double>(fill) - ema);
        const double err_s = (ema - static_cast<double>(target)) / rate;
        rs.set_ratio(1.0 + std::clamp(err_s * 0.02, -0.003, 0.003));
        const size_t want = static_cast<size_t>(std::ceil(rate / 100.0 * rs.ratio()));
        in.assign(want * 2, 0);
        size_t got = 0;
        {
            std::lock_guard<std::mutex> l(fifo_mu_);
            if (fifo_gen_ != gen_fifo) continue;
            const size_t cap = fifo_.size() / 2;
            got = std::min(want, fifo_fill_);
            for (size_t i = 0; i < got; i++) {
                const size_t at = (fifo_head_ + i) % cap;
                in[2 * i] = fifo_[2 * at];
                in[2 * i + 1] = fifo_[2 * at + 1];
            }
            fifo_head_ = (fifo_head_ + got) % cap;
            fifo_fill_ -= got;
        }
        if (got < want) {
            // ran dry: the rest silence, and the buffer filled again before more is played (unless the phone stopped)
            if (sl::mono_ms() - last_audio_ms_.load() < STREAM_GAP_MS) {
                underruns_.fetch_add(1);
                LOGD("bt-audio", "the buffer ran dry");
            }
            prebuffer = true;
        }
        out.resize(want * 2 + 64);
        const size_t made = rs.process(in.data(), want, out.data(), out.size() / 2);
        if (made && hooks_.write(reinterpret_cast<const uint8_t*>(out.data()), made * 4, 100) == OutputFns::NOT_OURS)
            gen_out = 0;
    }
}

#endif
