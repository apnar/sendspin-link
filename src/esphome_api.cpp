// sendspin-link: the ESPHome native API (esphome_api.h says what and why).  A reduced port of echo-dot-assist's
// hassmic/proto_esphome.c (MIT; https://github.com/Gamer92000/echo-dot-assist src/hassmic/proto_esphome.c as of
// commit db6fb23, 2026-12-11): the framing, the Noise handshake and key provisioning, the Sendspin capability and
// pairing token.  Compare against it for fixes made there.
#include "esphome_api.h"
#include "util/log.h"
#include "util/netinfo.h"

#include "util/clock.h"
#include "util/fs.h"
#include "util/text.h"

#include <noise/protocol.h>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>

namespace {

// Message ids (api.proto's `option (id)`)
enum : unsigned {
    HELLO_REQ = 1, HELLO_RESP = 2, AUTH_REQ = 3, AUTH_RESP = 4, DISCONNECT_REQ = 5, DISCONNECT_RESP = 6,
    PING_REQ = 7, PING_RESP = 8, DEVICE_INFO_REQ = 9, DEVICE_INFO_RESP = 10, LIST_ENTITIES_REQ = 11,
    LIST_BINARY_SENSOR = 12, LIST_SENSOR = 16, LIST_SWITCH = 17, LIST_TEXT_SENSOR = 18, LIST_DONE = 19,
    SUBSCRIBE_STATES = 20, BINARY_SENSOR_STATE = 21, SENSOR_STATE = 25, SWITCH_STATE = 26, TEXT_SENSOR_STATE = 27,
    SWITCH_COMMAND = 33, GET_TIME_REQ = 36, GET_TIME_RESP = 37, LIST_NUMBER = 49, NUMBER_STATE = 50, NUMBER_COMMAND = 51, LIST_SELECT = 52,
    SELECT_STATE = 53, SELECT_COMMAND = 54, LIST_BUTTON = 61, BUTTON_COMMAND = 62, SET_KEY_REQ = 124,
    SET_KEY_RESP = 125, DEVICE_CAPS_REQ = 149, DEVICE_CAPS_RESP = 150, SENDSPIN_TOKEN_REQ = 159,
    SENDSPIN_TOKEN_RESP = 160,
};
enum { SS_FEAT_PAIRING_TOKEN = 1 };
enum { SS_TOKEN_NOT_READY = 0, SS_TOKEN_OK = 1, SS_TOKEN_ENCRYPTION_REQUIRED = 2, SS_TOKEN_DISABLED = 3 };
constexpr int MAX_CLIENTS = 4;
constexpr int64_t TIME_ASK_MS = 6LL * 3600 * 1000;     // the time again every 6 h of a connection (ask_time_all)

constexpr size_t MAX_MESSAGE = 16384;    // what Home Assistant sends us is small; more is not a client of ours

// ---- protobuf's wire format, as much as this needs
struct Pb {
    std::string b;
    void varint(uint64_t v) {
        do { uint8_t c = v & 0x7f; v >>= 7; if (v) c |= 0x80; b += static_cast<char>(c); } while (v);
    }
    void u(int f, uint64_t v) { if (v) { varint(static_cast<uint64_t>(f) << 3); varint(v); } }
    void bytes(int f, const std::string& s) { if (!s.empty()) { varint(static_cast<uint64_t>(f) << 3 | 2); varint(s.size()); b += s; } }
    void str(int f, const std::string& s) { bytes(f, s); }
    void fixed32(int f, uint32_t v) {
        varint(static_cast<uint64_t>(f) << 3 | 5);
        for (int i = 0; i < 4; i++) b += static_cast<char>(v >> (8 * i) & 0xff);
    }
    void flt(int f, float v) { uint32_t x; std::memcpy(&x, &v, 4); fixed32(f, x); }
    void sint(int f, int32_t v) { u(f, (static_cast<uint32_t>(v) << 1) ^ static_cast<uint32_t>(v >> 31)); }
};

struct Field { unsigned field = 0, wire = 0; uint64_t v = 0; const uint8_t* data = nullptr; size_t len = 0; };

bool uvarint(const uint8_t** p, const uint8_t* end, uint64_t* out) {
    uint64_t v = 0;
    for (int sh = 0; sh < 64 && *p < end; sh += 7) {
        uint8_t c = *(*p)++;
        v |= static_cast<uint64_t>(c & 0x7f) << sh;
        if (!(c & 0x80)) { *out = v; return true; }
    }
    return false;
}

// One field, or false at the end or on anything malformed (what comes before a key is set comes from anyone)
bool next(const uint8_t** p, const uint8_t* end, Field* f) {
    uint64_t k, v;
    if (!uvarint(p, end, &k) || !(k >> 3) || (k >> 3) > 0x1fffffffu) return false;
    *f = Field{};
    f->field = static_cast<unsigned>(k >> 3);
    f->wire = k & 7;
    switch (f->wire) {
        case 0: if (!uvarint(p, end, &v)) return false; f->v = v; break;
        case 1: if (end - *p < 8) return false; *p += 8; break;
        case 2:
            if (!uvarint(p, end, &v) || static_cast<uint64_t>(end - *p) < v) return false;
            f->data = *p; f->len = static_cast<size_t>(v); *p += v;
            break;
        case 5: { if (end - *p < 4) return false; uint32_t x = 0; for (int i = 0; i < 4; i++) x |= static_cast<uint32_t>((*p)[i]) << (8 * i); f->v = x; *p += 4; break; }
        default: return false;
    }
    return true;
}

// ---- base64 (the key as Home Assistant sends and the file keeps it): exactly n bytes, else false
bool b64_key(const std::string& in, uint8_t* out, size_t n) {
    std::string raw;
    raw.reserve(in.size());   // (no reallocation: no copy of the key left behind unwiped)
    bool ok = sl::b64_decode(in, &raw) && raw.size() == n;
    if (ok) std::memcpy(out, raw.data(), n);
    std::fill(raw.begin(), raw.end(), '\0');
    return ok;
}

void wipe(void* p, size_t n) { volatile uint8_t* c = static_cast<volatile uint8_t*>(p); while (n--) *c++ = 0; }

bool read_full(int fd, void* buf, size_t n) {
    uint8_t* p = static_cast<uint8_t*>(buf);
    while (n) {
        ssize_t r = ::recv(fd, p, n, 0);
        if (r <= 0) { if (r < 0 && errno == EINTR) continue; return false; }
        p += r;
        n -= static_cast<size_t>(r);
    }
    return true;
}

// nonblock: what does not fit the socket's buffer now is a failure (a client that stopped reading; its connection
// is closed and Home Assistant reconnects), so a stalled client never holds up the caller (the main loop publishes)
bool write_full(int fd, const void* buf, size_t n, bool nonblock = false) {
    const uint8_t* p = static_cast<const uint8_t*>(buf);
    while (n) {
        ssize_t w = ::send(fd, p, n, MSG_NOSIGNAL | (nonblock ? MSG_DONTWAIT : 0));
        if (w <= 0) { if (w < 0 && errno == EINTR) continue; return false; }
        p += w;
        n -= static_cast<size_t>(w);
    }
    return true;
}

// A Noise frame: 0x01, the length big-endian, the bytes (a handshake message or a ciphertext)
bool write_frame(int fd, const uint8_t* d, size_t n, bool nonblock = false) {
    if (n > 0xffff) return false;
    std::string f;
    f += '\x01';
    f += static_cast<char>(n >> 8);
    f += static_cast<char>(n & 0xff);
    f.append(reinterpret_cast<const char*>(d), n);
    return write_full(fd, f.data(), f.size(), nonblock);
}

// The body of a Noise frame whose 0x01 was read
long read_frame(int fd, uint8_t* buf) {
    uint8_t h[2];
    if (!read_full(fd, h, 2)) return -1;
    size_t len = static_cast<size_t>(h[0]) << 8 | h[1];
    return len && !read_full(fd, buf, len) ? -1 : static_cast<long>(len);
}

}  // namespace

struct EsphomeApi::Client {
    int fd = -1;
    bool established = false;   // handshake done (Noise) or a first message read (plaintext): under mu_
    int64_t since = 0;          // accepted at (now_ms)
    bool states = false;        // subscribed to states
    bool enc = false;           // Noise frames
    bool keyed = false;         // with the device key (not the zero PSK of adoption)
    int64_t time_asked = 0;     // when the time was last asked for on this connection (now_ms)
    bool dead = false;          // a send failed: the connection is being closed, nothing more goes to it (mu_)
    NoiseCipherState* tx = nullptr;
    NoiseCipherState* rx = nullptr;
    ~Client() {
        if (tx) noise_cipherstate_free(tx);
        if (rx) noise_cipherstate_free(rx);
    }
};

EsphomeApi::EsphomeApi(uint16_t port, std::string key_path, Handlers h)
    : port_(port), key_path_(std::move(key_path)), h_(std::move(h)) {}

EsphomeApi::~EsphomeApi() {
    run_.store(false);
    wake_.wake();
    if (accept_.joinable()) accept_.join();
    if (listen_fd_ >= 0) ::close(listen_fd_);
    {
        std::lock_guard<std::mutex> l(mu_);
        for (auto& c : clients_) ::shutdown(c->fd, SHUT_RDWR);
    }
    {   // the readers see their sockets shut, end and remove themselves
        std::lock_guard<std::mutex> l(workers_mu_);
        for (auto& w : workers_) w.thread.join();
        workers_.clear();
    }
    wipe(key_, sizeof key_);
}

// The key file, read without the lock held (key_set: what it held, for key_apply under the lock)
std::string EsphomeApi::key_read() const {
    std::string t;
    if (!sl::fs::read_all(key_path_, &t, 128)) return "";
    return t;
}

void EsphomeApi::key_apply(std::string& text) {
    have_key_ = false;
    if (!text.empty()) {
        if (b64_key(text, key_, sizeof key_)) have_key_ = true;
        else LOGW("esphome", "%s is not a key, ignored", key_path_.c_str());
    }
    wipe(text.data(), text.size());
}

bool EsphomeApi::start() {
    std::string k = key_read();
    { std::lock_guard<std::mutex> l(mu_); key_apply(k); }
    listen_fd_ = sl::net::listen_tcp(port_, 4);   // (IPv6 and IPv4)
    if (listen_fd_ < 0) {
        LOGW("esphome", "port %u: %s", port_, sl::log::err().c_str());
        return false;
    }
    run_.store(true);
    accept_ = std::thread([this] { accept_run(); });
    LOGI("esphome", "API on port %u (%s)", port_, has_key() ? "encrypted, key set" : "no key yet: Home Assistant sets one when it adopts the device");
    return true;
}

bool EsphomeApi::has_key() { std::lock_guard<std::mutex> l(mu_); return have_key_; }

int EsphomeApi::connected() { std::lock_guard<std::mutex> l(mu_); return static_cast<int>(clients_.size()); }

int EsphomeApi::keyed_connected() {
    std::lock_guard<std::mutex> l(mu_);
    int n = 0;
    for (auto& c : clients_) n += c->keyed;
    return n;
}

// lock held.  Only Home Assistant itself (the keyed connection) may set the clock: nobody else on the network
void EsphomeApi::ask_time(Client& c, bool force) {
    if (!c.keyed || !h_.time) return;
    if (!force && c.time_asked && sl::mono_ms() - c.time_asked < TIME_ASK_MS) return;
    c.time_asked = sl::mono_ms();
    send(c, GET_TIME_REQ, "");
}

// lock held.  b64: as Home Assistant sends it; empty clears
bool EsphomeApi::key_set(const std::string& b64) {
    if (b64.empty()) {
        if (::unlink(key_path_.c_str()) && errno != ENOENT) { LOGW("esphome", "cannot remove %s", key_path_.c_str()); return false; }
        wipe(key_, sizeof key_);
        have_key_ = false;
        LOGI("esphome", "key cleared, Home Assistant may adopt the device again");
        return true;
    }
    uint8_t raw[32];
    if (b64.size() > 64 || !b64_key(b64, raw, sizeof raw)) { LOGW("esphome", "refused a key that is not 32 bytes"); return false; }
    std::string tmp = key_path_ + ".tmp";
    int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    std::string line = sl::b64_encode(std::string(reinterpret_cast<const char*>(raw), 32)) + "\n";
    bool ok = fd >= 0 && ::write(fd, line.data(), line.size()) == static_cast<ssize_t>(line.size()) && fsync(fd) == 0;
    if (fd >= 0) ::close(fd);
    if (ok) ok = ::rename(tmp.c_str(), key_path_.c_str()) == 0;
    wipe(&line[0], line.size());
    if (!ok) { ::unlink(tmp.c_str()); wipe(raw, 32); LOGW("esphome", "cannot write %s", key_path_.c_str()); return false; }
    std::memcpy(key_, raw, 32);
    wipe(raw, 32);
    have_key_ = true;
    LOGI("esphome", "key set, only encrypted connections with it from now on");
    return true;
}

bool EsphomeApi::forget_key() {
    bool ok;
    {
        std::lock_guard<std::mutex> l(mu_);
        ok = key_set("");
        for (auto& c : clients_) ::shutdown(c->fd, SHUT_RDWR);
    }
    if (ok && on_key_changed) on_key_changed();
    return ok;
}

void EsphomeApi::relist() {
    std::lock_guard<std::mutex> l(mu_);
    for (auto& c : clients_) ::shutdown(c->fd, SHUT_RDWR);
}

void EsphomeApi::accept_run() {
    while (run_.load()) {
        pollfd p[2] = {{listen_fd_, POLLIN, 0}, {wake_.fd(), POLLIN, 0}};
        if (poll(p, 2, wake_.timeout_ms()) <= 0 || !(p[0].revents & POLLIN)) continue;
        sockaddr_storage pa{};
        socklen_t pl = sizeof pa;
        int fd = ::accept4(listen_fd_, reinterpret_cast<sockaddr*>(&pa), &pl, SOCK_CLOEXEC);
        // not from the setup access point (an open network: a Link without a key would be adopted by anyone in
        // range), whichever of the Link's addresses it dialled; Home Assistant reaches the Link on its own network
        if (fd >= 0 && sl::net::from_setup_ap(pa)) {
            ::close(fd);
            continue;
        }
        if (fd < 0) continue;
        int one = 1;
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
        // until the handshake (or a first plaintext message) a client has 10 s; then 90 s for the rest of a message
        // once it has begun, and between messages the device pings a quiet link (await_message).  See serve()
        timeval tv{10, 0};
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        timeval stv{10, 0};
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &stv, sizeof stv);
        int sndbuf = 128 * 1024;   // the entity list and every state at once, with room to spare (send() never waits)
        setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &sndbuf, sizeof sndbuf);
        auto c = std::make_shared<Client>();
        c->fd = fd;
        c->since = sl::mono_ms();
        {
            std::lock_guard<std::mutex> l(mu_);
            if (static_cast<int>(clients_.size()) >= MAX_CLIENTS) {
                // full: the oldest connection that never got through its handshake makes room (its thread sees the
                // socket shut and leaves), so connections left silent cannot keep Home Assistant out
                std::shared_ptr<Client> old;
                for (auto& x : clients_)
                    if (!x->established && x->fd >= 0 && (!old || x->since < old->since)) old = x;
                if (!old) {
                    LOGW("esphome", "client refused, %d connected already", MAX_CLIENTS);
                    ::close(fd);
                    continue;
                }
                LOGI("esphome", "all %d connections in use, dropping one that never finished its handshake", MAX_CLIENTS);
                ::shutdown(old->fd, SHUT_RDWR);
            }
            clients_.push_back(c);
        }
        auto done = std::make_shared<std::atomic<bool>>(false);
        std::lock_guard<std::mutex> l(workers_mu_);
        for (auto it = workers_.begin(); it != workers_.end();) {   // the ones that ended: joined
            if (it->done->load()) {
                it->thread.join();
                it = workers_.erase(it);
            } else {
                ++it;
            }
        }
        workers_.push_back({std::thread([this, c, done] { serve(c); done->store(true); }), done});
    }
}

void EsphomeApi::serve_fd(int fd) {
    auto c = std::make_shared<Client>();
    c->fd = fd;
    std::string k = key_read();
    { std::lock_guard<std::mutex> l(mu_); key_apply(k); clients_.push_back(c); }   // (start() is not called here)
    serve(c);        // closes fd
}

// Client hello (ignored), handshake message 1, our server hello and message 2.  With a key only that key gets in;
// without one only the all-zero PSK, which is what Home Assistant adopts with.  True: encrypted from here on
bool EsphomeApi::handshake(Client& c) {
    // (no lock across these reads: a client that stalls here must not hold up anyone else's handshake)
    std::vector<uint8_t> bufv(65536);
    uint8_t* buf = bufv.data();
    uint8_t pre = 0;
    long n;
    if (read_frame(c.fd, buf) < 0 || !read_full(c.fd, &pre, 1) || pre != 1) return false;
    n = read_frame(c.fd, buf);
    if (n < 1 || buf[0] != 0) return false;
    uint8_t psk[32] = {};
    bool keyed;
    {
        std::lock_guard<std::mutex> l(mu_);
        keyed = have_key_;
        if (keyed) std::memcpy(psk, key_, 32);
    }
    Device d = h_.device();
    std::string mac_plain;
    for (char ch : d.mac) if (ch != ':') mac_plain += static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    std::string hello;
    hello += '\x01';                    // the protocol chosen: Noise
    hello += d.node;
    hello += '\0';
    hello += mac_plain;
    hello += '\0';
    if (!write_frame(c.fd, reinterpret_cast<const uint8_t*>(hello.data()), hello.size())) return false;

    NoiseHandshakeState* hs = nullptr;
    bool ok = noise_handshakestate_new_by_name(&hs, NOISE_NAME, NOISE_ROLE_RESPONDER) == NOISE_ERROR_NONE &&
              noise_handshakestate_set_prologue(hs, "NoiseAPIInit\0\0", 14) == NOISE_ERROR_NONE &&
              noise_handshakestate_set_pre_shared_key(hs, psk, 32) == NOISE_ERROR_NONE &&
              noise_handshakestate_start(hs) == NOISE_ERROR_NONE;
    wipe(psk, sizeof psk);
    if (ok) {
        NoiseBuffer mb, pb;
        uint8_t payload[256];
        noise_buffer_set_input(mb, buf + 1, static_cast<size_t>(n - 1));
        noise_buffer_set_output(pb, payload, sizeof payload);
        if (noise_handshakestate_read_message(hs, &mb, &pb) != NOISE_ERROR_NONE) {
            static const char fail[] = "\x01Handshake MAC failure";     // what the client reports as a wrong key
            write_frame(c.fd, reinterpret_cast<const uint8_t*>(fail), sizeof fail - 1);
            LOGW("esphome", "handshake with the wrong key (%s)",
                         keyed ? "not the device key" : "no key set yet: the zero PSK was expected");
            noise_handshakestate_free(hs);
            return false;
        }
    }
    uint8_t out[1 + 128];
    NoiseBuffer ob;
    noise_buffer_set_output(ob, out + 1, sizeof out - 1);
    NoiseCipherState *tx = nullptr, *rx = nullptr;
    ok = ok && noise_handshakestate_write_message(hs, &ob, nullptr) == NOISE_ERROR_NONE &&
         noise_handshakestate_split(hs, &tx, &rx) == NOISE_ERROR_NONE;
    if (hs) noise_handshakestate_free(hs);
    if (!ok) {
        if (tx) noise_cipherstate_free(tx);
        if (rx) noise_cipherstate_free(rx);
        LOGW("esphome", "handshake failed");
        return false;
    }
    out[0] = 0;                         // handshake OK
    std::lock_guard<std::mutex> l(mu_); // no state may overtake it
    c.tx = tx;
    c.rx = rx;
    c.enc = true;
    c.keyed = keyed;
    return write_frame(c.fd, out, ob.size + 1);
}

// lock held
void EsphomeApi::send(Client& c, unsigned type, const std::string& body) {
    if (c.fd < 0 || c.dead) return;
    bool ok;
    if (c.enc) {
        // inside: type and length big-endian, then the message; the cipher adds its 16-byte tag
        if (body.size() > 0xffff - 4 - 16) { LOGW("esphome", "message %u too long", type); return; }
        std::string pt;
        pt += static_cast<char>(type >> 8);
        pt += static_cast<char>(type & 0xff);
        pt += static_cast<char>(body.size() >> 8);
        pt += static_cast<char>(body.size() & 0xff);
        pt += body;
        std::string ct(pt.size() + 16, '\0');
        std::memcpy(&ct[0], pt.data(), pt.size());
        NoiseBuffer b;
        noise_buffer_set_inout(b, reinterpret_cast<uint8_t*>(&ct[0]), pt.size(), ct.size());
        ok = noise_cipherstate_encrypt(c.tx, &b) == NOISE_ERROR_NONE &&
             write_frame(c.fd, reinterpret_cast<const uint8_t*>(ct.data()), b.size, true);
    } else {
        Pb h;
        h.b += '\0';
        h.varint(body.size());
        h.varint(type);
        h.b += body;
        ok = write_full(c.fd, h.b.data(), h.b.size(), true);
    }
    if (!ok) {
        c.dead = true;
        LOGW("esphome", "a client stopped reading: closing it");
        ::shutdown(c.fd, SHUT_RDWR);   // its reader cleans up
    }
}

std::string EsphomeApi::state_msg(const Entity& e, const State& s, unsigned* type) {
    Pb b;
    b.fixed32(1, e.key);
    switch (e.kind) {
        case Kind::BINARY_SENSOR: *type = BINARY_SENSOR_STATE; b.u(2, s.b); b.u(3, s.missing); break;
        case Kind::SENSOR: *type = SENSOR_STATE; b.flt(2, s.f); b.u(3, s.missing); break;
        case Kind::SWITCH: *type = SWITCH_STATE; b.u(2, s.b); break;
        case Kind::TEXT_SENSOR: *type = TEXT_SENSOR_STATE; b.str(2, s.s); b.u(3, s.missing); break;
        case Kind::NUMBER: *type = NUMBER_STATE; b.flt(2, s.f); b.u(3, s.missing); break;
        case Kind::SELECT: *type = SELECT_STATE; b.str(2, s.s); b.u(3, s.missing); break;
        case Kind::BUTTON: *type = 0; break;     // no state
    }
    return b.b;
}

void EsphomeApi::publish(uint32_t key) {
    const auto list = h_.entities();
    for (const auto& e : *list) {
        if (e.key != key) continue;
        unsigned type = 0;
        std::string m = state_msg(e, h_.state(key), &type);
        if (!type) return;
        std::lock_guard<std::mutex> l(mu_);
        for (auto& c : clients_) if (c->states) send(*c, type, m);
        return;
    }
}

// The time again from each keyed connection whose last answer is 6 h old.  Not tied to Home Assistant's pings: its
// client pings only a link that is quiet on our side, which one that publishes states never is
void EsphomeApi::ask_time_all() {
    if (!h_.want_time || !h_.want_time()) return;
    std::lock_guard<std::mutex> l(mu_);
    for (auto& c : clients_)
        if (c->established) ask_time(*c, false);
}

void EsphomeApi::publish_all() {
    const auto list = h_.entities();
    std::vector<std::pair<unsigned, std::string>> msgs;
    for (const auto& e : *list) {
        unsigned type = 0;
        std::string m = state_msg(e, h_.state(e.key), &type);
        if (type) msgs.push_back({type, m});
    }
    std::lock_guard<std::mutex> l(mu_);
    for (auto& c : clients_)
        if (c->states) for (auto& [t, m] : msgs) send(*c, t, m);
}

// False: close the connection
bool EsphomeApi::handle(Client& c, unsigned type, const uint8_t* p, size_t len) {
    const uint8_t* end = p + len;
    Field f;
    {
        std::lock_guard<std::mutex> l(mu_);
        // in before the key was set (the client that set it has had its answer): the key counts from here on
        if (have_key_ && !c.keyed && type != DISCONNECT_REQ) {
            LOGW("esphome", "closing a connection without the key");
            return false;
        }
    }
    switch (type) {
        case HELLO_REQ: {
            Device d = h_.device();
            Pb b;
            b.u(1, 1);
            b.u(2, API_MINOR);
            b.str(3, "sendspin-link " + d.version);
            b.str(4, d.node);
            std::lock_guard<std::mutex> l(mu_);
            send(c, HELLO_RESP, b.b);
            break;
        }
        case AUTH_REQ: { std::lock_guard<std::mutex> l(mu_); send(c, AUTH_RESP, ""); break; }   // no password
        case DISCONNECT_REQ: { std::lock_guard<std::mutex> l(mu_); send(c, DISCONNECT_RESP, ""); return false; }
        case PING_REQ: {
            bool want = h_.want_time && h_.want_time();
            std::lock_guard<std::mutex> l(mu_);
            send(c, PING_RESP, "");
            if (want) ask_time(c, false);
            break;
        }
        case GET_TIME_RESP: {
            uint32_t epoch = 0;
            std::string tz;
            while (next(&p, end, &f)) {
                if (f.field == 1 && f.wire == 5) epoch = static_cast<uint32_t>(f.v);
                else if (f.field == 2 && f.data) tz.assign(reinterpret_cast<const char*>(f.data), f.len);
            }
            bool keyed;
            { std::lock_guard<std::mutex> l(mu_); keyed = c.keyed; }
            if (keyed && epoch && h_.time && (!h_.want_time || h_.want_time())) h_.time(epoch, tz);
            break;
        }
        case DEVICE_INFO_REQ: {
            Device d = h_.device();
            bool provisionable;
            { std::lock_guard<std::mutex> l(mu_); provisionable = !have_key_; }
            Pb b;
            b.str(2, d.node);
            b.str(3, d.mac);
            b.str(4, ESPHOME_VERSION);
            b.str(5, __DATE__ ", " __TIME__);
            // With a project name Home Assistant shows its two halves as manufacturer and model, and the project
            // version as the firmware (model and manufacturer fields then go unused)
            b.str(6, d.model);
            b.str(8, "sendspin-link." + d.model);
            b.str(9, d.version);
            if (d.web_port) b.u(10, d.web_port);
            b.str(12, "Amazon");
            b.str(13, d.friendly);
            b.u(19, 1);                     // api_encryption_supported
            b.u(26, provisionable);         // api_encryption_provisionable: Home Assistant sets the key
            std::lock_guard<std::mutex> l(mu_);
            send(c, DEVICE_INFO_RESP, b.b);
            break;
        }
        case DEVICE_CAPS_REQ: {
            // The client id is the player id Music Assistant knows us by (public: every Sendspin hello carries
            // it); with PAIRING_TOKEN Home Assistant asks for the token and Music Assistant pairs by itself
            std::string id = h_.sendspin_client_id ? h_.sendspin_client_id() : "";
            Pb b;
            if (!id.empty()) {
                Pb s;
                s.u(1, SS_FEAT_PAIRING_TOKEN);
                s.str(2, id);
                b.bytes(6, s.b);
            }
            std::lock_guard<std::mutex> l(mu_);
            send(c, DEVICE_CAPS_RESP, b.b);
            break;
        }
        case SENDSPIN_TOKEN_REQ: {
            // Only over the connection with the device key, as ESPHome hands it out: whoever has the token can pair a
            // server with this player.  No key yet: ENCRYPTION_REQUIRED; Home Assistant asks again once it set one
            bool keyed;
            { std::lock_guard<std::mutex> l(mu_); keyed = c.keyed; }
            std::string id = h_.sendspin_client_id ? h_.sendspin_client_id() : "";
            Pb b;
            if (id.empty()) b.u(1, SS_TOKEN_DISABLED);
            else if (!keyed) b.u(1, SS_TOKEN_ENCRYPTION_REQUIRED);
            else {
                std::string tok = h_.pairing_token ? h_.pairing_token() : "";
                if (tok.empty()) b.u(1, SS_TOKEN_NOT_READY);
                else { b.u(1, SS_TOKEN_OK); b.str(2, tok); }
                wipe(&tok[0], tok.size());
            }
            std::lock_guard<std::mutex> l(mu_);
            send(c, SENDSPIN_TOKEN_RESP, b.b);
            wipe(&b.b[0], b.b.size());
            break;
        }
        case LIST_ENTITIES_REQ: {
            std::vector<std::pair<unsigned, std::string>> msgs;
            const auto table = h_.entities();   // (held: the loop must not outlive the table)
            for (const auto& e : *table) {
                Pb b;
                b.str(1, e.object_id);
                b.fixed32(2, e.key);
                b.str(3, e.name);
                unsigned t = 0;
                switch (e.kind) {
                    case Kind::BINARY_SENSOR:
                        t = LIST_BINARY_SENSOR;
                        b.str(5, e.device_class); b.u(7, e.disabled_by_default); b.str(8, e.icon); b.u(9, e.category);
                        break;
                    case Kind::SENSOR:
                        t = LIST_SENSOR;
                        b.str(5, e.icon); b.str(6, e.unit); b.u(7, static_cast<uint64_t>(e.decimals));
                        b.str(9, e.device_class); b.u(10, e.state_class); b.u(12, e.disabled_by_default); b.u(13, e.category);
                        break;
                    case Kind::SWITCH:
                        t = LIST_SWITCH;
                        b.str(5, e.icon); b.u(7, e.disabled_by_default); b.u(8, e.category); b.str(9, e.device_class);
                        break;
                    case Kind::TEXT_SENSOR:
                        t = LIST_TEXT_SENSOR;
                        b.str(5, e.icon); b.u(6, e.disabled_by_default); b.u(7, e.category); b.str(8, e.device_class);
                        break;
                    case Kind::NUMBER:
                        t = LIST_NUMBER;
                        b.str(5, e.icon); b.flt(6, e.min); b.flt(7, e.max); b.flt(8, e.step); b.u(9, e.disabled_by_default);
                        b.u(10, e.category); b.str(11, e.unit); b.u(12, e.mode); b.str(13, e.device_class);
                        break;
                    case Kind::SELECT:
                        t = LIST_SELECT;
                        b.str(5, e.icon);
                        for (auto& o : e.options) b.str(6, o);
                        b.u(7, e.disabled_by_default); b.u(8, e.category);
                        break;
                    case Kind::BUTTON:
                        t = LIST_BUTTON;
                        b.str(5, e.icon); b.u(6, e.disabled_by_default); b.u(7, e.category); b.str(8, e.device_class);
                        break;
                }
                msgs.push_back({t, b.b});
            }
            std::lock_guard<std::mutex> l(mu_);
            for (auto& [t, m] : msgs) send(c, t, m);
            send(c, LIST_DONE, "");
            break;
        }
        case SUBSCRIBE_STATES: {
            { std::lock_guard<std::mutex> l(mu_); c.states = true; }
            std::vector<std::pair<unsigned, std::string>> msgs;
            const auto table = h_.entities();   // (held: the loop must not outlive the table)
            for (const auto& e : *table) {
                unsigned t = 0;
                std::string m = state_msg(e, h_.state(e.key), &t);
                if (t) msgs.push_back({t, m});
            }
            bool want = h_.want_time && h_.want_time();
            std::lock_guard<std::mutex> l(mu_);
            for (auto& [t, m] : msgs) send(c, t, m);
            if (want) ask_time(c, true);
            break;
        }
        case SWITCH_COMMAND: case NUMBER_COMMAND: case SELECT_COMMAND: case BUTTON_COMMAND: {
            uint32_t key = 0;
            State v;
            bool has_key = false;
            while (next(&p, end, &f)) {
                if (f.field == 1 && f.wire == 5) { key = static_cast<uint32_t>(f.v); has_key = true; }
                else if (f.field == 2 && type == SWITCH_COMMAND && f.wire == 0) v.b = f.v != 0;
                else if (f.field == 2 && type == NUMBER_COMMAND && f.wire == 5) { uint32_t x = static_cast<uint32_t>(f.v); std::memcpy(&v.f, &x, 4); }
                else if (f.field == 2 && type == SELECT_COMMAND && f.data) v.s.assign(reinterpret_cast<const char*>(f.data), f.len);
            }
            // (a command needs the key field; protobuf leaves a zero out, and no entity of ours has key 0)
            if (has_key && h_.command) h_.command(key, v);
            break;
        }
        case SET_KEY_REQ: {
            // Without a key: from an encrypted (zero-PSK) connection only, so the key never crosses the network
            // readable.  With one: only from a connection that has it (Home Assistant rotating or clearing it)
            std::string k;
            while (next(&p, end, &f)) if (f.field == 1 && f.data) k.assign(reinterpret_cast<const char*>(f.data), f.len);
            bool ok = false, changed = false;
            {
                std::lock_guard<std::mutex> l(mu_);
                if (have_key_ ? c.keyed : c.enc) {
                    ok = key_set(k);
                    changed = ok;
                    if (ok && have_key_) c.keyed = true;
                } else {
                    LOGW("esphome", "key change refused (%s connection)", have_key_ ? "unkeyed" : "plaintext");
                }
                Pb b;
                b.u(1, ok);
                send(c, SET_KEY_RESP, b.b);
            }
            wipe(&k[0], k.size());
            if (changed && on_key_changed) on_key_changed();
            break;
        }
        default:
            break;      // subscriptions to logs, actions, HA states, time: nothing of ours uses them
    }
    return true;
}

// Between messages: Home Assistant's client sends nothing on a quiet connection and counts on the device to ping it,
// as ESPHome devices do.  So 60 s of silence gets a ping, and 30 s more without a byte (the answer, or anything) ends
// the connection.  (Without the ping every connection was dropped after 90 s: docs/findings.md)
bool EsphomeApi::await_message(Client& c) {
    for (int wait_ms : {60000, 30000}) {
        pollfd p{c.fd, POLLIN, 0};
        int r;
        do r = poll(&p, 1, wait_ms);
        while (r < 0 && errno == EINTR);
        if (r != 0) return r > 0;
        if (wait_ms == 60000) {
            std::lock_guard<std::mutex> l(mu_);
            send(c, PING_REQ, "");
        }
    }
    return false;
}

void EsphomeApi::serve(const std::shared_ptr<Client>& cp) {
    Client& c = *cp;
    std::vector<uint8_t> buf(65536), pt(65536);
    uint8_t pre = 0;
    bool keyed_dev;
    { std::lock_guard<std::mutex> l(mu_); keyed_dev = have_key_; }
    bool ok = read_full(c.fd, &pre, 1);
    if (ok && pre == 1) {
        ok = handshake(c);
    } else if (ok && keyed_dev) {               // the client sees 0x01 and reports "requires encryption"
        LOGW("esphome", "plaintext connection refused, the device has a key");
        write_frame(c.fd, nullptr, 0);
        ok = false;
    } else if (ok && pre != 0) {
        ok = false;
    }
    if (ok) LOGI("esphome", "client connected (%s)", c.enc ? (c.keyed ? "encrypted" : "zero PSK, to set the key") : "plaintext");
    for (bool first = true; ok; first = false) {
        if (!first && !await_message(c)) break;
        unsigned type;
        size_t len;
        const uint8_t* msg;
        if (c.enc) {
            long fl;
            if (!read_full(c.fd, &pre, 1) || pre != 1) break;
            fl = read_frame(c.fd, buf.data());
            if (fl < 0) break;
            NoiseBuffer b;
            noise_buffer_set_inout(b, buf.data(), static_cast<size_t>(fl), buf.size());
            if (noise_cipherstate_decrypt(c.rx, &b) != NOISE_ERROR_NONE || b.size < 4) {
                LOGW("esphome", "bad frame, closing");
                break;
            }
            type = static_cast<unsigned>(buf[0]) << 8 | buf[1];
            len = static_cast<size_t>(buf[2]) << 8 | buf[3];
            if (len != b.size - 4) break;
            msg = buf.data() + 4;
        } else {
            if (!first && !read_full(c.fd, &pre, 1)) break;
            if (pre != 0) break;
            uint64_t l64 = 0, t64 = 0;
            uint8_t vb[10];
            auto rd_varint = [&](uint64_t* out) {
                for (int i = 0; i < 10; i++) {
                    if (!read_full(c.fd, &vb[i], 1)) return false;
                    if (!(vb[i] & 0x80)) { const uint8_t* q = vb; return uvarint(&q, vb + i + 1, out); }
                }
                return false;
            };
            if (!rd_varint(&l64) || !rd_varint(&t64) || l64 > MAX_MESSAGE) break;
            len = static_cast<size_t>(l64);
            type = static_cast<unsigned>(t64);
            if (len && !read_full(c.fd, pt.data(), len)) break;
            msg = pt.data();
        }
        if (first) {
            // through the handshake (or a first plaintext message): the long timeout, and no longer evictable
            timeval tv{90, 0};
            setsockopt(c.fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
            std::lock_guard<std::mutex> l(mu_);
            c.established = true;
        }
        if (!handle(c, type, msg, len)) break;
    }
    std::lock_guard<std::mutex> l(mu_);
    ::close(c.fd);
    c.fd = -1;
    for (auto it = clients_.begin(); it != clients_.end(); ++it)
        if (it->get() == &c) { clients_.erase(it); break; }
    LOGI("esphome", "client disconnected (%zu left)", clients_.size());
}
