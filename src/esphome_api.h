// sendspin-link: Home Assistant's ESPHome native API, server side, as much of it as the Link needs: the device
// shows up in Home Assistant like an ESPHome device, its settings and status as entities, and Music Assistant
// pairs with its Sendspin player by itself.
//
// Message numbers and fields follow ESPHome's esphome/components/api/api.proto; the framing, the encryption and the
// key provisioning follow what echo-dot-assist's hassmic (MIT) does in src/hassmic/proto_esphome.c, from which this
// is a reduced port:
//
//   encryption   Noise_NNpsk0_25519_ChaChaPoly_SHA256 (noise-c, the library sendspin-cpp already carries), prologue
//                "NoiseAPIInit\0\0".  The device starts without a key: Home Assistant adopts it over a Noise
//                connection with the all-zero PSK and sets a key (NoiseEncryptionSetKeyRequest), then reconnects with
//                it; from then on only that key gets in.  Deleting the device in Home Assistant sends an empty key,
//                which starts over; so does the settings page's "Forget Home Assistant's key".  Without a key a
//                plaintext connection is taken too (an older Home Assistant, a test client).
//   pairing      API 1.15's DeviceCapabilitiesResponse names the Sendspin client id with PAIRING_TOKEN; Home Assistant
//                asks for the token (SendspinPairingTokenRequest) and Music Assistant pairs with it, nothing to copy.
//                The token only goes over the connection that has the device key.
//   entities     selects, numbers, switches, sensors, binary and text sensors, buttons, from a table the caller
//                gives (handlers.entities); states from handlers.state, commands to handlers.command.  No media
//                player: the Music Assistant integration already makes one.
//
// One thread accepts, one per client reads (at most 4 clients); sends from any thread under one lock.  The handlers
// are never called with that lock held, so they may take their own locks and call publish() from elsewhere.
#pragma once

#include "util/waker.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

class EsphomeApi {
public:
    enum class Kind { BINARY_SENSOR, SENSOR, SWITCH, TEXT_SENSOR, NUMBER, SELECT, BUTTON };
    enum Category { NONE = 0, CONFIG = 1, DIAGNOSTIC = 2 };

    struct Entity {
        Kind kind;
        uint32_t key;
        std::string object_id, name, icon, device_class, unit;
        int category = NONE;
        std::vector<std::string> options;   // select
        float min = 0, max = 0, step = 1;   // number
        int mode = 0;                       // number: 0 auto, 1 box, 2 slider
        int decimals = 0;                   // sensor
        int state_class = 0;                // sensor: 1 measurement, 2 total increasing
        bool disabled_by_default = false;
    };
    struct State {          // a state, or a command's value: b (switch, binary), f (number, sensor), s (select, text)
        bool missing = false;
        bool b = false;
        float f = 0;
        std::string s;
    };
    struct Device {
        std::string node;           // the ESPHome node name: a host name, stable (Home Assistant matches it)
        std::string friendly;       // shown as the device's name
        std::string mac;            // "AA:BB:CC:DD:EE:FF": Home Assistant's unique id for the device
        std::string version;        // ours (project_version)
        std::string model;          // project_name's second half, as Home Assistant shows it
        uint16_t web_port = 0;      // the device page links to http://<host>:<it>
    };
    struct Handlers {
        std::function<Device()> device;
        // the entity table, shared (made once by the caller: publishing a state looks it up, so it is never copied)
        std::function<std::shared_ptr<const std::vector<Entity>>()> entities;
        std::function<State(uint32_t key)> state;
        std::function<void(uint32_t key, const State& value)> command;
        std::function<std::string()> sendspin_client_id;    // empty: no Sendspin pairing offered
        std::function<std::string()> pairing_token;
        // The time from Home Assistant (GetTimeRequest/Response, whole seconds) and its timezone as a POSIX TZ rule
        // ("" when it sent none).  Asked only over the connection with the device key, when it subscribes and then
        // every 6 h (ask_time_all), and only while want_time says so: it decides which clock the Link keeps
        std::function<bool()> want_time;
        std::function<void(uint32_t epoch, const std::string& tz)> time;
    };

    EsphomeApi(uint16_t port, std::string key_path, Handlers h);
    ~EsphomeApi();
    EsphomeApi(const EsphomeApi&) = delete;
    EsphomeApi& operator=(const EsphomeApi&) = delete;

    bool start();
    uint16_t port() const { return port_; }

    // A state changed: sent to every client that subscribed (call without holding a lock handlers.state takes)
    void publish(uint32_t key);
    void ask_time_all();     // main loop, now and then: Home Assistant's time again where it is due
    void publish_all();
    // The entity list changed: ESPHome has no message for that, so the links close and Home Assistant lists again
    void relist();

    void serve_fd(int fd);          // one connection on a connected socket, as the accept thread does (fuzz harness)

    bool has_key();
    bool forget_key();              // the settings page: Home Assistant adopts the device again
    int connected();
    int keyed_connected();          // connections that hold the device key (Home Assistant itself)
    // Called whenever the key changes (set, cleared): the mDNS record names whether there is one
    std::function<void()> on_key_changed;

    static constexpr const char* NOISE_NAME = "Noise_NNpsk0_25519_ChaChaPoly_SHA256";
    static constexpr int API_MINOR = 15;                    // 1.15: DeviceCapabilities, Sendspin's pairing token
    static constexpr const char* ESPHOME_VERSION = "2026.8.2";   // the release that speaks 1.15 (as hassmic names)

private:
    struct Client;
    void accept_run();
    void serve(const std::shared_ptr<Client>& c);
    bool await_message(Client& c);   // false: the client went quiet (a ping unanswered)
    bool handshake(Client& c);
    bool handle(Client& c, unsigned type, const uint8_t* p, size_t len);
    void send(Client& c, unsigned type, const std::string& body);
    void send_state(Client& c, uint32_t key);
    void ask_time(Client& c, bool force);
    std::string state_msg(const Entity& e, const State& s, unsigned* type);
    bool key_set(const std::string& b64);
    std::string key_read() const;
    void key_apply(std::string& text);   // (mu_; wipes text)

    uint16_t port_;
    std::string key_path_;
    Handlers h_;
    int listen_fd_ = -1;
    std::thread accept_;
    std::atomic<bool> run_{false};
    sl::Waker wake_;                // the accept thread's stop

    struct Worker {                 // a client's thread
        std::thread thread;
        std::shared_ptr<std::atomic<bool>> done;
    };
    std::mutex workers_mu_;         // workers_ (the accept thread and the destructor)
    std::vector<Worker> workers_;
    std::mutex mu_;                 // clients_, the key, every send
    std::vector<std::shared_ptr<Client>> clients_;
    uint8_t key_[32] = {};
    bool have_key_ = false;
};
