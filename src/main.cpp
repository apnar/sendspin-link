// sendspin-link: a Sendspin player and line-in source for the Amazon Echo Link (MT8167), on sendspin-cpp, under
// Linux (the mainline kernel, an Alpine userspace).
//
// Player role: decoded audio straight to ALSA at the stream's own rate (alsa_output), the CS42526's hardware
// volume (link_hw).  Source role: the selected input (RCA, optical,
// coax: link_hw) captured straight from ALSA (alsa_capture) and streamed to the server, Music Assistant's Sendspin
// Source plugin turning it into a Live Input; the input's level drives the signal-present report.  Controller
// role: the action button plays and pauses; the knob sets this player's volume, shown on the white LEDs.
// Discovery: _sendspin._tcp through our own mDNS responder (mdns_responder), so the server dials our WebSocket; -s dials a
// known server as well.  Settings: settings.conf in the state folder and, on Linux, network.conf, both
// changed through the settings page the daemon serves itself (web_ui; docs/settings.md).  Home Assistant: an ESPHome
// device (esphome_api; docs/home-assistant.md), through which Music Assistant pairs by itself.
#include "sendspin/client.h"
#include "sendspin/controller_role.h"
#include "sendspin/player_role.h"
#include "sendspin/source_role.h"

#include "file_persistence_provider.h"
#include "esphome_api.h"
#include "settings.h"
#include "web_ui.h"
#include "net_iface.h"
#include "improv.h"
// Targets (CMake SL_TARGET): link (Linux on the Link: SL_LINK_HW, a static musl build), host (a PC: stand-ins for
// protocol tests against a real server)
#ifdef SL_LINK_HW
#include "alsa_capture.h"
#include "alsa_output.h"
#include "link_hw.h"
#endif
#ifdef SL_LINK_HW
#include "mdns_responder.h"
#else
#include "host_audio.h"
#endif

#include <cmath>
#include <sys/utsname.h>
#include <getopt.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <poll.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <thread>

using namespace sendspin;

#ifndef SENDSPIN_LINK_VERSION
#define SENDSPIN_LINK_VERSION "dev"
#endif

static std::atomic<bool> g_quit{false};
static void on_signal(int) { g_quit.store(true); }

static int64_t mono_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// The output as the player listener drives it, whichever backend it is
struct OutputFns {
    std::function<bool(uint32_t, uint8_t, uint8_t)> configure;
    std::function<size_t(const uint8_t*, size_t, uint32_t)> write;
    std::function<void()> clear;
};

struct Player : PlayerRoleListener {
    OutputFns out;
    std::function<void(uint8_t, bool)> volume;      // the volume and mute as they now are
    AudioFormat fmt{};
    bool open = false;
    std::atomic<uint32_t> rate{0};                  // the stream's format, for the status page
    std::atomic<uint8_t> bits{0};
    std::atomic<int64_t> last_audio_ms{0};
    std::atomic<uint8_t> vol{100};
    std::atomic<bool> muted{false};

    size_t on_audio_output(std::span<const uint8_t> pcm, const AudioFormat& format, uint32_t timeout_ms) override {
        if (!open || format != fmt) {
            open = out.configure(format.sample_rate, format.channels, format.bits_per_sample);
            fmt = format;
            rate.store(format.sample_rate);
            bits.store(format.bits_per_sample);
            if (!open) return pcm.size();   // unplayable: drop rather than stall the sync task
        }
        if (!pcm.empty()) last_audio_ms.store(mono_ms());
        return out.write(pcm.data(), pcm.size(), timeout_ms);
    }
    void on_stream_end() override { out.clear(); }
    std::atomic<bool> shown{false};                 // a change to show on the LEDs (main loop)
    void on_volume_changed(uint8_t v) override { vol.store(v); volume(v, muted.load()); shown.store(true); }
    void on_mute_changed(bool m) override { muted.store(m); volume(vol.load(), m); }
    bool playing() const { return mono_ms() - last_audio_ms.load() < 1500; }
};

struct Source : SourceRoleListener {
    AlsaCapture* cap = nullptr;
    void on_streaming_started() override { fprintf(stderr, "source: streaming\n"); cap->set_streaming(true); }
    void on_streaming_stopped() override { fprintf(stderr, "source: stopped\n"); cap->set_streaming(false); }
};

struct Net : SendspinNetworkProvider {
    bool is_network_ready() override { return true; }
};

// The player's volume over restarts (the library starts every run at 0 and reports that to the server, which
// takes it): state/volume, written a moment after it last changed
static uint8_t volume_load(const std::string& path, uint8_t dflt) {
    FILE* f = fopen(path.c_str(), "r");
    if (!f) return dflt;
    int v = dflt;
    if (fscanf(f, "%d", &v) != 1 || v < 0 || v > 100) v = dflt;
    fclose(f);
    return static_cast<uint8_t>(v);
}

static void volume_save(const std::string& path, uint8_t v) {
    std::string tmp = path + ".tmp";
    FILE* f = fopen(tmp.c_str(), "w");
    if (!f) return;
    fprintf(f, "%u\n", v);
    fflush(f);
    fsync(fileno(f));
    fclose(f);
    rename(tmp.c_str(), path.c_str());
}

#ifdef SL_LINK_HW
int latency_probe(int verbose);   // latency_probe.cpp
#endif

// A command of the system's: in a session of its own, with none of our descriptors but stdio (a child left running,
// link-net's trial, must not hold our sockets past a restart).  wait: its exit status; else at once (double fork,
// init reaps it) and 0
static int run_cmd(const std::vector<std::string>& args, bool wait) {
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        if (!wait && fork() != 0) _exit(0);
        setsid();
        for (int fd = 3; fd < 1024; fd++) close(fd);
        std::vector<char*> av;
        for (auto& a : args) av.push_back(const_cast<char*>(a.c_str()));
        av.push_back(nullptr);
        signal(SIGPIPE, SIG_DFL);
        execv(av[0], av.data());
        _exit(127);
    }
    int st = 0;
    waitpid(pid, &st, 0);
    return wait ? (WIFEXITED(st) ? WEXITSTATUS(st) : -1) : 0;
}

// A command's standard output (at most 64 kB, at most `secs` seconds), as run_cmd runs it
static std::string run_capture(const std::vector<std::string>& args, int secs) {
    int fd[2];
    if (pipe2(fd, O_CLOEXEC)) return "";
    pid_t pid = fork();
    if (pid < 0) { close(fd[0]); close(fd[1]); return ""; }
    if (pid == 0) {
        setsid();
        dup2(fd[1], 1);
        int nul = open("/dev/null", O_RDWR);
        if (nul >= 0) dup2(nul, 2);
        for (int f = 3; f < 1024; f++) close(f);
        std::vector<char*> av;
        for (auto& a : args) av.push_back(const_cast<char*>(a.c_str()));
        av.push_back(nullptr);
        signal(SIGPIPE, SIG_DFL);
        execv(av[0], av.data());
        _exit(127);
    }
    close(fd[1]);
    std::string out;
    int64_t end = mono_ms() + secs * 1000LL;
    char buf[4096];
    while (out.size() < 65536) {
        int64_t left = end - mono_ms();
        if (left <= 0) break;
        pollfd p{fd[0], POLLIN, 0};
        if (poll(&p, 1, static_cast<int>(left)) <= 0) break;
        ssize_t n = read(fd[0], buf, sizeof buf);
        if (n <= 0) break;
        out.append(buf, static_cast<size_t>(n));
    }
    close(fd[0]);
    if (mono_ms() >= end) kill(-pid, SIGKILL);     // its own session: the group goes too
    int st;
    waitpid(pid, &st, 0);
    return out;
}

// link-net's test join of a network beside the active interface (the settings page's, and a phone's setup): its
// last line, "ok signal=.. freq=.. ip=.." or "fail <why>"; "" for no answer
static std::string wifi_test_run(const NetworkSettings& n) {
    // the key and the passphrase go to link-net in a file only root can read, not on its command line (which any
    // process can read in /proc for as long as the test runs); link-net reads and removes it
    std::string keyarg = "-";
    if (!n.wifi_psk.empty()) {
        static const char* kf = "/run/link-net.wifitest";
        unlink(kf);
        int fd = ::open(kf, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        if (fd < 0) return "fail cannot hand the key to link-net";
        std::string body = n.wifi_psk + "\n" + (n.wifi_pass.empty() ? "-" : hex_encode(n.wifi_pass)) + "\n";
        bool wrote = ::write(fd, body.data(), body.size()) == static_cast<ssize_t>(body.size());
        ::close(fd);
        if (!wrote) { unlink(kf); return "fail cannot hand the key to link-net"; }
        keyarg = std::string("@") + kf;
    }
    std::string out = run_capture({"/usr/local/bin/link-net", "wifi-test", hex_encode(n.wifi_ssid), keyarg}, 120);
    unlink("/run/link-net.wifitest");    // (link-net removes it; this covers a link-net that never got to it)
    while (!out.empty() && (out.back() == '\n' || out.back() == ' ')) out.pop_back();
    if (size_t nl = out.rfind('\n'); nl != std::string::npos) out = out.substr(nl + 1);
    return out;
}

// link-net scan: "signal<TAB>freq<TAB>security<TAB>ssid" a line, strongest first
struct ScanLine { int signal, freq; std::string security, ssid; };
static std::vector<ScanLine> wifi_scan_lines() {
    std::vector<ScanLine> v;
    std::string out = run_capture({"/usr/local/bin/link-net", "scan"}, 90);
    size_t pos = 0;
    while (pos < out.size()) {
        size_t nl = out.find('\n', pos);
        if (nl == std::string::npos) nl = out.size();
        std::string line = out.substr(pos, nl - pos);
        pos = nl + 1;
        size_t a = line.find('\t'), b = a == std::string::npos ? a : line.find('\t', a + 1),
               c = b == std::string::npos ? b : line.find('\t', b + 1);
        if (c == std::string::npos) continue;
        v.push_back({atoi(line.substr(0, a).c_str()), atoi(line.substr(a + 1, b - a - 1).c_str()),
                     line.substr(b + 1, c - b - 1), line.substr(c + 1)});
    }
    return v;
}

// The wall clock (Linux on the Link).  Sendspin keeps its own clock against the server, so this one is only for logs
// and the time of day: from Home Assistant while it is connected (the time in whole seconds and its timezone, over
// the keyed connection), else ntpd with the network settings' servers (time_source; docs/settings.md "Time").
#define TIME_HA_FLAG "/run/time-ha"                          // link-net starts no ntpd while it exists
#define TZ_SAVED "/data/sendspin-linux/localtime"           // the zone file, kept on userdata (link-boot copies it)

// A minimal TZif (RFC 8536) whose footer is the POSIX TZ rule: musl reads the rule from there.  One transition long
// ago to UTC, so every real time is past the table and goes by the rule
static std::string tzif_from_posix(const std::string& posix) {
    auto u32 = [](std::string& o, uint32_t v) { for (int i = 3; i >= 0; i--) o += static_cast<char>(v >> (8 * i) & 0xff); };
    auto u64 = [](std::string& o, uint64_t v) { for (int i = 7; i >= 0; i--) o += static_cast<char>(v >> (8 * i) & 0xff); };
    auto header = [&](std::string& o) {
        o += "TZif2";
        o.append(15, '\0');
        u32(o, 0); u32(o, 0); u32(o, 0);    // isutcnt, isstdcnt, leapcnt
        u32(o, 1); u32(o, 1); u32(o, 4);    // timecnt, typecnt, charcnt
    };
    auto body = [&](std::string& o, bool wide) {
        if (wide) u64(o, static_cast<uint64_t>(INT64_C(-2147483648))); else u32(o, 0x80000000u);
        o += '\0';                          // the transition's type
        u32(o, 0); o += '\0'; o += '\0';    // ttinfo: UTC, not DST, name at 0
        o.append("UTC", 4);
    };
    std::string o;
    header(o); body(o, false);
    header(o); body(o, true);
    o += "\n" + posix + "\n";
    return o;
}

// A POSIX TZ rule as Home Assistant sends it: printable and bounded, and not a file name. musl reads TZ
// as a zoneinfo path when it starts with ':' or has a '/' before the first ','; a '/' after it is the
// rule's switch time ("CET-1CEST,M3.5.0,M10.5.0/3").
static bool tz_rule_ok(const std::string& tz) {
    if (tz.empty() || tz.size() > 100 || tz[0] == ':') return false;
    for (unsigned char c : tz) if (c < 0x20 || c > 0x7e) return false;
    size_t slash = tz.find('/');
    return slash == std::string::npos || tz.find(',') < slash;
}

static bool write_file(const std::string& path, const std::string& data, unsigned mode) {
    std::string tmp = path + ".tmp";
    int fd = open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, mode);
    if (fd < 0) return false;
    bool ok = ::write(fd, data.data(), data.size()) == static_cast<ssize_t>(data.size()) && fsync(fd) == 0;
    close(fd);
    if (ok) ok = rename(tmp.c_str(), path.c_str()) == 0;
    if (!ok) unlink(tmp.c_str());
    return ok;
}

// The interface link-net uses (eth0, wlan0) and Wi-Fi's signal (dBm, from iw; 0: none)
static std::string net_iface() {
    std::string s;
    if (FILE* f = fopen("/run/link-net.iface", "r")) {
        char b[16] = "";
        if (fscanf(f, "%15s", b) == 1) s = b;
        fclose(f);
    }
    return s;
}
// The SoC's temperature in °C (the thermal zone of the mainline kernel), NAN where there is none
static float soc_temp() {
    FILE* f = fopen("/sys/class/thermal/thermal_zone0/temp", "r");
    if (!f) return NAN;
    long mc = 0;
    bool ok = fscanf(f, "%ld", &mc) == 1;
    fclose(f);
    return ok ? static_cast<float>(mc) / 1000.0f : NAN;
}
// The CPU, its supply and the thermal limits (mainline kernel), for the settings page's System panel: read-only,
// straight from sysfs when the page asks.  "" where there is no cpufreq (the PC build).
static long sysfs_long(const std::string& path) {
    FILE* f = fopen(path.c_str(), "r");
    if (!f) return -1;
    long v = -1;
    if (fscanf(f, "%ld", &v) != 1) v = -1;
    fclose(f);
    return v;
}
static std::string sysfs_str(const std::string& path) {
    FILE* f = fopen(path.c_str(), "r");
    if (!f) return "";
    char b[64] = "";
    std::string s = fscanf(f, "%63s", b) == 1 ? b : "";
    fclose(f);
    return s;
}
static std::string system_json() {
    const std::string c = "/sys/devices/system/cpu/cpu0/cpufreq/";
    long cur = sysfs_long(c + "scaling_cur_freq");
    if (cur < 0) return "";
    // the regulator named vproc (the RT5738), found once (a function-local static: thread-safe initialisation)
    static const std::string vproc = [] {
        for (int i = 0; i < 32; i++) {
            std::string r = "/sys/class/regulator/regulator." + std::to_string(i) + "/";
            if (sysfs_str(r + "name") == "vproc") return r;
        }
        return std::string();
    }();
    std::string j = "{\"cpu_khz\":" + std::to_string(cur) +
        ",\"cpu_min_khz\":" + std::to_string(sysfs_long(c + "cpuinfo_min_freq")) +
        ",\"cpu_max_khz\":" + std::to_string(sysfs_long(c + "cpuinfo_max_freq")) +
        ",\"cap_khz\":" + std::to_string(sysfs_long(c + "scaling_max_freq")) +
        ",\"governor\":" + json_str(sysfs_str(c + "scaling_governor"));
    if (!vproc.empty())
        j += ",\"vproc_uv\":" + std::to_string(sysfs_long(vproc + "microvolts")) +
             ",\"vproc_min_uv\":" + std::to_string(sysfs_long(vproc + "min_microvolts")) +
             ",\"vproc_max_uv\":" + std::to_string(sysfs_long(vproc + "max_microvolts"));
    // the thermal zone's trip points (passive: the CPUs slow down; critical: the kernel powers off) and its cooling
    const std::string z = "/sys/class/thermal/thermal_zone0/";
    for (int t = 0; t < 4; t++) {
        std::string type = sysfs_str(z + "trip_point_" + std::to_string(t) + "_type");
        if (type.empty()) break;
        long mc = sysfs_long(z + "trip_point_" + std::to_string(t) + "_temp");
        if (type == "passive") j += ",\"throttle_mc\":" + std::to_string(mc);
        else if (type == "critical") j += ",\"critical_mc\":" + std::to_string(mc);
    }
    long st = sysfs_long(z + "cdev0/cur_state"), mx = sysfs_long(z + "cdev0/max_state");
    if (st >= 0) j += ",\"cooling_state\":" + std::to_string(st) + ",\"cooling_max\":" + std::to_string(mx);
    if (FILE* f = fopen("/proc/loadavg", "r")) {
        float l1 = 0;
        if (fscanf(f, "%f", &l1) == 1) { char b[16]; std::snprintf(b, sizeof b, "%.2f", l1); j += std::string(",\"load\":") + b; }
        fclose(f);
    }
    return j + "}";
}

// The security of the Wi-Fi connection in use (wpa_supplicant's key management): WPA3, WPA2 or Open
static std::string wifi_security() {
    FILE* p = popen("wpa_cli -p /run/wpa_supplicant -i wlan0 status 2>/dev/null", "r");
    if (!p) return "";
    char line[256];
    std::string km;
    while (fgets(line, sizeof line, p))
        if (!strncmp(line, "key_mgmt=", 9)) { km = line + 9; while (!km.empty() && (km.back() == '\n' || km.back() == '\r')) km.pop_back(); }
    pclose(p);
    if (km.empty()) return "";
    if (km.rfind("SAE", 0) == 0 || km.find("SAE") != std::string::npos) return "WPA3";
    if (km == "NONE") return "Open";
    return "WPA2";
}
static int wifi_signal() {
    FILE* p = popen("iw dev wlan0 link 2>/dev/null", "r");      // "signal: -44 dBm"
    if (!p) return 0;
    char line[256];
    int sig = 0;
    while (fgets(line, sizeof line, p)) sscanf(line, " signal: %d", &sig);
    pclose(p);
    return sig;
}

static std::string read_tail(const std::string& path, size_t max) {
    FILE* f = fopen(path.c_str(), "r");
    if (!f) return "(no log at " + path + ")\n";
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    long from = size > static_cast<long>(max) ? size - static_cast<long>(max) : 0;
    fseek(f, from, SEEK_SET);
    std::string out(static_cast<size_t>(size - from), '\0');
    out.resize(fread(out.data(), 1, out.size(), f));
    fclose(f);
    if (from) if (size_t nl = out.find('\n'); nl != std::string::npos) out.erase(0, nl + 1);
    return out;
}

static long uptime_s() {
    FILE* f = fopen("/proc/uptime", "r");
    double u = 0;
    if (f) { if (fscanf(f, "%lf", &u) != 1) u = 0; fclose(f); }
    return static_cast<long>(u);
}

// The Ethernet MAC ("AA:BB:CC:DD:EE:FF"): Home Assistant's unique id for the device and the end of its node name.
// eth0 on the Link; elsewhere the first interface with one
static std::string iface_mac() {
    auto read = [](const std::string& ifc) {
        std::string m;
        if (FILE* f = fopen(("/sys/class/net/" + ifc + "/address").c_str(), "r")) {
            char b[32] = "";
            if (fscanf(f, "%31s", b) == 1) m = b;
            fclose(f);
        }
        for (auto& c : m) c = static_cast<char>(toupper(static_cast<unsigned char>(c)));
        return m == "00:00:00:00:00:00" ? std::string() : m;
    };
    std::string m = read("eth0");
    if (!m.empty()) return m;
    ifaddrs* ifs = nullptr;
    if (!getifaddrs(&ifs)) {
        for (ifaddrs* i = ifs; i && m.empty(); i = i->ifa_next)
            if (!(i->ifa_flags & IFF_LOOPBACK)) m = read(i->ifa_name);
        freeifaddrs(ifs);
    }
    return m.empty() ? "02:00:00:00:00:01" : m;
}

// Home Assistant's entities (esphome_api.h): the device's own settings and its status.  Keys are a promise (Home
// Assistant keeps an entity by its key): a new entity takes a new key, a removed one's key is never used again
enum : uint32_t {
    HK_INPUT = 1, HK_PRIORITY, HK_LINE_OUT, HK_LINE_LEVEL, HK_MAX_VOLUME, HK_THRESHOLD, HK_HOLD, HK_KNOB, HK_BUTTON,
    HK_LED_BRIGHTNESS, HK_LED_VOLUME, HK_LINE_IN,
    HK_SUB_OUT = 13, HK_SUB_XOVER, HK_SUB_LEVEL, HK_SUB_POLARITY, HK_MAINS_HP,
    HK_SIGNAL = 20, HK_LEVEL, HK_CUR_INPUT, HK_HEADPHONES, HK_STREAMING,
    HK_CONNECTION = 25, HK_WIFI_SIGNAL, HK_SOC_TEMP,
    HK_RESTART = 30,
};
struct Choice { const char* value; const char* label; };
static const Choice INPUT_CHOICES[] = {{"auto", "Automatic"}, {"rca", "RCA"}, {"optical", "Optical"}, {"coax", "Coaxial"}};
static const Choice PRIORITY_CHOICES[] = {{"optical", "Optical first"}, {"coax", "Coaxial first"}};
static const Choice LINE_OUT_CHOICES[] = {{"variable", "Volume-controlled"}, {"fixed", "Fixed line level"}};
static const Choice SUB_CHOICES[] = {{"lowpass", "Low-pass (Link crossover)"}, {"full", "Full range"}, {"off", "Off"}};
static const Choice POLARITY_CHOICES[] = {{"normal", "Normal"}, {"inverted", "Inverted"}};
static const Choice BUTTON_CHOICES[] = {{"play_pause", "Play / pause"}, {"mute", "Mute / unmute"}, {"none", "Nothing"}};

template <size_t N> static std::string label_of(const Choice (&c)[N], const std::string& v) {
    for (auto& x : c) if (v == x.value) return x.label;
    return "";
}
template <size_t N> static std::string value_of(const Choice (&c)[N], const std::string& label) {
    for (auto& x : c) if (label == x.label) return x.value;
    return "";
}
template <size_t N> static std::vector<std::string> labels(const Choice (&c)[N]) {
    std::vector<std::string> v;
    for (auto& x : c) v.push_back(x.label);
    return v;
}

static std::vector<EsphomeApi::Entity> ha_entities(bool hw, bool net) {
    using E = EsphomeApi::Entity;
    using K = EsphomeApi::Kind;
    std::vector<E> v;
    auto add = [&](E e) { v.push_back(std::move(e)); };
    E e;
    if (hw) {
        e = {}; e.kind = K::SELECT; e.key = HK_INPUT; e.object_id = "input"; e.name = "Input"; e.icon = "mdi:import";
        e.category = EsphomeApi::CONFIG; e.options = labels(INPUT_CHOICES); add(e);
        e = {}; e.kind = K::SELECT; e.key = HK_PRIORITY; e.object_id = "digital_input_priority"; e.name = "Digital input priority";
        e.icon = "mdi:sort"; e.category = EsphomeApi::CONFIG; e.options = labels(PRIORITY_CHOICES); add(e);
        e = {}; e.kind = K::SELECT; e.key = HK_LINE_OUT; e.object_id = "rca_outputs"; e.name = "RCA outputs"; e.icon = "mdi:export";
        e.category = EsphomeApi::CONFIG; e.options = labels(LINE_OUT_CHOICES); add(e);
        e = {}; e.kind = K::NUMBER; e.key = HK_LINE_LEVEL; e.object_id = "rca_fixed_level"; e.name = "RCA fixed level";
        e.icon = "mdi:volume-equal"; e.category = EsphomeApi::CONFIG; e.min = 0; e.max = 100; e.step = 1; e.unit = "%"; e.mode = 2; add(e);
        e = {}; e.kind = K::SELECT; e.key = HK_SUB_OUT; e.object_id = "sub_out"; e.name = "Sub out"; e.icon = "mdi:speaker";
        e.category = EsphomeApi::CONFIG; e.options = labels(SUB_CHOICES); add(e);
        e = {}; e.kind = K::NUMBER; e.key = HK_SUB_XOVER; e.object_id = "sub_crossover"; e.name = "Sub crossover";
        e.icon = "mdi:sine-wave"; e.category = EsphomeApi::CONFIG; e.min = 40; e.max = 200; e.step = 5; e.unit = "Hz"; e.mode = 2;
        e.device_class = "frequency"; add(e);
        e = {}; e.kind = K::NUMBER; e.key = HK_SUB_LEVEL; e.object_id = "sub_level"; e.name = "Sub level";
        e.icon = "mdi:tune-vertical"; e.category = EsphomeApi::CONFIG; e.min = -12; e.max = 12; e.step = 1; e.unit = "dB"; e.mode = 2; add(e);
        e = {}; e.kind = K::SELECT; e.key = HK_SUB_POLARITY; e.object_id = "sub_polarity"; e.name = "Sub polarity";
        e.icon = "mdi:swap-vertical"; e.category = EsphomeApi::CONFIG; e.options = labels(POLARITY_CHOICES); add(e);
        e = {}; e.kind = K::SWITCH; e.key = HK_MAINS_HP; e.object_id = "rca_high_pass"; e.name = "RCA high-pass at the crossover";
        e.icon = "mdi:filter"; e.category = EsphomeApi::CONFIG; add(e);
    }
    e = {}; e.kind = K::NUMBER; e.key = HK_MAX_VOLUME; e.object_id = "maximum_volume"; e.name = "Maximum volume";
    e.icon = "mdi:volume-high"; e.category = EsphomeApi::CONFIG; e.min = 10; e.max = 100; e.step = 1; e.unit = "%"; e.mode = 2; add(e);
    e = {}; e.kind = K::SWITCH; e.key = HK_LINE_IN; e.object_id = "line_in_streaming"; e.name = "Line-in streaming";
    e.icon = "mdi:record-player"; e.category = EsphomeApi::CONFIG; add(e);
    e = {}; e.kind = K::NUMBER; e.key = HK_THRESHOLD; e.object_id = "signal_threshold"; e.name = "Signal threshold";
    e.icon = "mdi:waveform"; e.category = EsphomeApi::CONFIG; e.min = -90; e.max = -10; e.step = 1; e.unit = "dBFS"; e.mode = 2; add(e);
    e = {}; e.kind = K::NUMBER; e.key = HK_HOLD; e.object_id = "silence_before_stopped"; e.name = "Silence before stopped";
    e.icon = "mdi:timer-sand"; e.category = EsphomeApi::CONFIG; e.min = 1; e.max = 600; e.step = 1; e.unit = "s"; e.mode = 1;
    e.device_class = "duration"; add(e);
    if (hw) {
        e = {}; e.kind = K::NUMBER; e.key = HK_KNOB; e.object_id = "knob_sensitivity"; e.name = "Knob sensitivity";
        e.icon = "mdi:knob"; e.category = EsphomeApi::CONFIG; e.min = 1; e.max = 10; e.step = 1; e.mode = 2; add(e);
        e = {}; e.kind = K::SELECT; e.key = HK_BUTTON; e.object_id = "action_button"; e.name = "Action button";
        e.icon = "mdi:gesture-tap-button"; e.category = EsphomeApi::CONFIG; e.options = labels(BUTTON_CHOICES); add(e);
        e = {}; e.kind = K::NUMBER; e.key = HK_LED_BRIGHTNESS; e.object_id = "light_brightness"; e.name = "Light brightness";
        e.icon = "mdi:brightness-6"; e.category = EsphomeApi::CONFIG; e.min = 0; e.max = 100; e.step = 1; e.unit = "%"; e.mode = 2; add(e);
        e = {}; e.kind = K::SWITCH; e.key = HK_LED_VOLUME; e.object_id = "show_volume_on_ring"; e.name = "Show volume on the ring";
        e.icon = "mdi:circle-slice-5"; e.category = EsphomeApi::CONFIG; add(e);
    }
    e = {}; e.kind = K::BINARY_SENSOR; e.key = HK_SIGNAL; e.object_id = "input_signal"; e.name = "Input signal";
    e.device_class = "sound"; add(e);
    e = {}; e.kind = K::BINARY_SENSOR; e.key = HK_STREAMING; e.object_id = "line_in_streaming_now"; e.name = "Line-in streaming now";
    e.icon = "mdi:access-point"; e.device_class = "running"; add(e);
    e = {}; e.kind = K::SENSOR; e.key = HK_LEVEL; e.object_id = "input_level"; e.name = "Input level"; e.icon = "mdi:waveform";
    e.unit = "dBFS"; e.decimals = 0; e.state_class = 1; e.category = EsphomeApi::DIAGNOSTIC; add(e);
    if (hw) {
        e = {}; e.kind = K::TEXT_SENSOR; e.key = HK_CUR_INPUT; e.object_id = "current_input"; e.name = "Current input";
        e.icon = "mdi:import"; add(e);
        e = {}; e.kind = K::BINARY_SENSOR; e.key = HK_HEADPHONES; e.object_id = "headphones"; e.name = "Headphones";
        e.device_class = "plug"; e.category = EsphomeApi::DIAGNOSTIC; add(e);
    }
    if (net) {
        e = {}; e.kind = K::TEXT_SENSOR; e.key = HK_CONNECTION; e.object_id = "connection"; e.name = "Connection";
        e.icon = "mdi:lan-connect"; e.category = EsphomeApi::DIAGNOSTIC; add(e);
        e = {}; e.kind = K::SENSOR; e.key = HK_WIFI_SIGNAL; e.object_id = "wifi_signal"; e.name = "Wi-Fi signal";
        e.icon = "mdi:wifi"; e.unit = "dBm"; e.device_class = "signal_strength"; e.state_class = 1;
        e.category = EsphomeApi::DIAGNOSTIC; add(e);
    }
    if (!std::isnan(soc_temp())) {
        e = {}; e.kind = K::SENSOR; e.key = HK_SOC_TEMP; e.object_id = "soc_temperature"; e.name = "SoC temperature";
        e.icon = "mdi:thermometer"; e.unit = "\u00b0C"; e.device_class = "temperature"; e.state_class = 1;
        e.category = EsphomeApi::DIAGNOSTIC; add(e);
    }
    e = {}; e.kind = K::BUTTON; e.key = HK_RESTART; e.object_id = "restart"; e.name = "Restart"; e.device_class = "restart";
    e.category = EsphomeApi::CONFIG; add(e);
    return v;
}

// What the status page shows, copied by the main loop (the web thread only reads it)
struct Status {
    bool connected = false, synced = false, playing = false, muted = false, signal = false, streaming = false;
    bool headphones = false;
    uint32_t rate = 0;
    uint8_t bits = 0, volume = 0;
    float level = -120;
    uint16_t delay_ms = 0;
    std::string input = "-";
    std::string iface;           // eth0, wlan0 ("" where link-net does not run)
    int wifi_signal = 0;         // dBm while on Wi-Fi
    float soc_temp = NAN;        // °C (mainline kernel)
    std::string wifi_security;   // WPA3, WPA2, Open while on Wi-Fi
    std::string clock_source;    // "Home Assistant", "NTP" ("" off Linux)
    int64_t clock_set = 0;       // when Home Assistant last set it (Unix time), 0: not yet
};

#ifdef SL_LINK_HW
static constexpr unsigned DEFAULT_WEB_PORT = 80;
#else
static constexpr unsigned DEFAULT_WEB_PORT = 8080;   // a PC: no root needed
#endif

static void usage(const char* p) {
    fprintf(stderr,
            "usage: %s [options]\n"
            "  -n NAME       name shown in Music Assistant (default \"Echo Link\")\n"
            "  -d DIR        state folder: identity and pairing (default /data/local/sendspin-link)\n"
            "  -s URL        also dial this server (ws://host:port/sendspin)\n"
            "  -p PORT       our WebSocket port (default %u)\n"
            "  -l MS         output latency below the output, ms (default 0.3: the DAC's share of the measured round\n"
            "                trip, -L)\n"
            "  -c DEVICE     line-in capture: ALSA PCM device on card 0 (default 1, \"Line In Capture\"); -1 = no\n"
            "                source role\n"
            "  -i INPUT      auto (default: optical or coax when plugged, else RCA), rca, optical or coax\n"
            "  -t DBFS       signal-present threshold (default -50)\n"
            "  -k STEP       volume points per knob step (default 2)\n"
            "  -w PORT       the settings page's port (default %u; 0: none)\n"
            "  -e PORT       the ESPHome API's port, for Home Assistant (default 6053; 0: none)\n"
            "  -N FILE       the network settings, Linux on the Link (default /data/sendspin-linux/network.conf)\n"
            "                (-n, -i, -t, -k: defaults; the state folder's settings.conf, which the page writes, wins)\n"
            "  -m            no mDNS announcement\n"
            "  -H HOST       mDNS host name (default echo-link: echo-link.local)\n"
            "  -L            measure: the analog round trip with the line out wired to the line in, then exit\n"
            "  -v            info logging (-vv debug); note: info shows the Pairing PSK on first boot\n",
            p, SendspinClientConfig::DEFAULT_SERVER_PORT, DEFAULT_WEB_PORT);
}

int main(int argc, char** argv) {
    std::string name = "Echo Link", state = "/data/local/sendspin-link", server, input = "auto",
                mdns_host = "echo-link", netconf = "/data/sendspin-linux/network.conf";
    unsigned port = SendspinClientConfig::DEFAULT_SERVER_PORT, web_port = DEFAULT_WEB_PORT, esphome_port = 6053;
    double latency_ms = -1;
    int capdev = 1, knob_step = 2;
    double threshold = -50.0;
    int verbose = 0;
    bool mdns = true, probe = false;
    for (int c; (c = getopt(argc, argv, "n:d:s:p:l:c:i:t:k:w:e:N:H:mLvh")) != -1;) {
        switch (c) {
            case 'n': name = optarg; break;
            case 'd': state = optarg; break;
            case 's': server = optarg; break;
            case 'p': port = static_cast<unsigned>(atoi(optarg)); break;
            case 'l': latency_ms = atof(optarg); break;
            case 'c': capdev = atoi(optarg); break;
            case 'i': input = optarg; break;
            case 't': threshold = atof(optarg); break;
            case 'k': knob_step = atoi(optarg); break;
            case 'w': web_port = static_cast<unsigned>(atoi(optarg)); break;
            case 'e': esphome_port = static_cast<unsigned>(atoi(optarg)); break;
            case 'N': netconf = optarg; break;
            case 'm': mdns = false; break;
            case 'H': mdns_host = optarg; break;
            case 'L': probe = true; break;
            case 'v': verbose++; break;
            default: usage(argv[0]); return c == 'h' ? 0 : 2;
        }
    }
    (void)mdns_host;     // the Link build's
    // alsa: the DAC's own delay below the DMA.  Measured on the Link (sendspin-link -L, line out wired to line in,
    // 2026-12-09): 1.745 ms round trip beyond the driver's figures, the DAC, the ADC and the CS8422's SRC together;
    // 0.3 ms of it taken as the DAC's (a delta-sigma DAC's filter: tenths of a millisecond), the rest the capture's
    // (alsa_capture.h CAPTURE_LATENCY_US).  An estimate of the split, not a measurement of it
    if (latency_ms < 0) latency_ms = 0.3;
#ifdef SL_LINK_HW
    if (probe) return latency_probe(verbose);
#else
    (void)probe;
#endif
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    signal(SIGPIPE, SIG_IGN);
    mkdir(state.c_str(), 0700);

    // Settings: the command line's as defaults, then settings.conf (the page's)
    const std::string settings_path = state + "/settings.conf";
    Settings cfg;
    {
        std::map<std::string, std::string> d = {{"name", name}, {"input", input},
                                                {"signal_threshold", std::to_string(static_cast<int>(threshold))},
                                                {"knob_step", std::to_string(knob_step)}};
        std::string err;
        settings_apply(cfg, d, &err);
        if (!err.empty()) fprintf(stderr, "options: %s", err.c_str());
        settings_load(cfg, settings_path);
    }
    name = cfg.name;
    if (!cfg.line_in) capdev = -1;
#ifdef SL_LINK_HW
    { NetworkSettings n; n.hostname = mdns_host; network_load(n, netconf); mdns_host = n.hostname; }
#endif
    std::mutex cfg_mu;                       // cfg, status: the main loop and the web thread
    std::atomic<bool> cfg_changed{true};     // the main loop applies cfg (true: once at start)
    std::atomic<int64_t> restart_at{0};      // mono_ms to exit at, for init to start us again (0: none)
    Status status;
    // Warnings only by default: at INFO the library logs the Pairing PSK it provisions on first boot
    SendspinClient::set_log_level(verbose >= 2 ? LogLevel::DEBUG : verbose ? LogLevel::INFO : LogLevel::WARN);
    fprintf(stderr, "sendspin-link %s: \"%s\", state %s, port %u\n", SENDSPIN_LINK_VERSION, name.c_str(),
            state.c_str(), port);

    SendspinClientConfig config;
    config.name = name;
    config.product_name = "Echo Link (sendspin-link)";
    config.manufacturer = "Amazon";
    config.software_version = SENDSPIN_LINK_VERSION;
    config.server_port = static_cast<uint16_t>(port);
    SendspinClient client(std::move(config));

    PlayerRoleConfig pc;
#ifdef SL_LINK_HW
    {
        // The DACs take the stream's own rate (no resampling of a CD's 44.1 kHz), 24 bits.  The sound card runs the
        // codecs in single-speed mode (32-48 kHz: the CS8406's and CS8422's rates), so nothing above 48 kHz is
        // offered; Music Assistant resamples hi-res sources
        for (uint32_t rate : {48000u, 44100u})
            for (uint8_t bits : {24, 16}) pc.audio_formats.push_back({SendspinCodecFormat::FLAC, 2, rate, bits});
        pc.audio_formats.push_back({SendspinCodecFormat::PCM, 2, 48000, 16});
    }
#else
    {
        pc.audio_formats = {
            {SendspinCodecFormat::FLAC, 2, 48000, 16},
#ifdef SENDSPIN_ENABLE_OPUS
            {SendspinCodecFormat::OPUS, 2, 48000, 16},
#endif
            {SendspinCodecFormat::PCM, 2, 48000, 16},
        };
    }
#endif
    auto& player = client.add_player(std::move(pc));
    auto played = [&player](uint32_t frames, int64_t finish_us) { player.notify_audio_played(frames, finish_us); };
    Player player_listener;

#ifdef SL_LINK_HW
    LinkHw hw(verbose);
    hw.route_init();
    auto apply_hw = [&](const Settings& c) {
        hw.set_input_mode(c.input == "rca" ? LinkHw::InputMode::RCA : c.input == "optical" ? LinkHw::InputMode::OPTICAL
                          : c.input == "coax" ? LinkHw::InputMode::COAX : LinkHw::InputMode::AUTO);
        hw.set_coax_first(c.auto_priority == "coax");
        hw.set_output_options(c.line_out == "fixed", c.line_out_level, c.max_volume);
        hw.set_led_brightness(c.led_brightness);
        hw.set_led_volume(c.led_volume);
    };
    apply_hw(cfg);
    hw.poll_input();
    auto alsa = std::make_unique<AlsaOutput>(static_cast<int64_t>(latency_ms * 1000), played);
    player_listener.out = {[&](uint32_t r, uint8_t c, uint8_t b) { return alsa->configure(r, c, b); },
                           [&](const uint8_t* d, size_t n, uint32_t t) { return alsa->write(d, n, t); },
                           [&] { alsa->clear(); }};
    player_listener.volume = [&hw](uint8_t v, bool m) { hw.set_volume(v, m); };
    hw.on_sub_trim = [&alsa](int t) { alsa->set_sub_trim(t); };
#else
    HostOutput host_out(static_cast<int64_t>(latency_ms * 1000), played);
    player_listener.out = {[&](uint32_t r, uint8_t c, uint8_t b) { return host_out.configure(r, c, b); },
                           [&](const uint8_t* d, size_t n, uint32_t t) { return host_out.write(d, n, t); },
                           [&] { host_out.clear(); }};
    player_listener.volume = [&](uint8_t v, bool m) { host_out.set_volume(v); host_out.set_muted(m); };
#endif
    player.set_listener(&player_listener);
    auto& controller = client.add_controller();

    SourceRole* source = nullptr;
    std::unique_ptr<AlsaCapture> cap;
    Source source_listener;
    if (capdev >= 0) {
        SourceRoleConfig sc;
        sc.sample_rate = AlsaCapture::RATE;
        sc.channels = AlsaCapture::CHANNELS;
        sc.bit_depth = 16;
        sc.codec = SendspinCodecFormat::FLAC;
        source = &client.add_source(sc);
        cap = std::make_unique<AlsaCapture>(capdev, cfg.signal_threshold, [source](const uint8_t* pcm, size_t len, int64_t t) {
            source->write_audio(pcm, len, t);
        });
        source_listener.cap = cap.get();
        source->set_listener(&source_listener);
    }

    Net net;
    FilePersistenceProvider persist(state + "/sendspin.state");
    client.set_network_provider(&net);
    client.set_persistence_provider(&persist);

    if (!client.start()) { fprintf(stderr, "client start failed\n"); return 1; }
    fprintf(stderr, "client id %s\n", std::string(client.client_id()).c_str());
    // The pairing token (client id + Pairing PSK) is a secret: a 0600 file in the state folder, never the
    // log.  Music Assistant pairs with it (tools/ma-pair.py reads it on stdin)
    const std::string client_id_str(client.client_id());
    std::string pairing_token_str;
    if (auto tok = client.client_pairing_token()) {
        pairing_token_str.assign(tok->data(), tok->size());
        std::string path = state + "/pairing-token";
        int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
        if (fd >= 0) { (void)!::write(fd, tok->data(), tok->size()); (void)!::write(fd, "\n", 1); ::close(fd); }
        fprintf(stderr, "pairing token in %s\n", path.c_str());
    }
#ifdef SL_LINK_HW
    std::unique_ptr<MdnsResponder> announce;
    if (mdns) {
        announce = std::make_unique<MdnsResponder>(name, mdns_host, static_cast<uint16_t>(port), "/sendspin");
        announce->start();
    }
#endif
#ifdef SL_LINK_HW
    if (!hw.start_controls()) fprintf(stderr, "controls: none found\n");
#else
    (void)mdns;
#endif
    const std::string vol_path = state + "/volume";
    uint8_t saved = volume_load(vol_path, 30);
    if (cfg.startup_volume != "last") saved = static_cast<uint8_t>(atoi(cfg.startup_volume.c_str()));
    player_listener.vol.store(saved);
    player_listener.volume(saved, false);
    player.update_volume(saved);
#ifdef SL_LINK_HW
    hw.leds_ready(saved);
#endif
    auto vol_changed = std::chrono::steady_clock::time_point{};
    bool vol_dirty = false;

    // The settings page
    const bool has_hw =
#ifdef SL_LINK_HW
        true;
#else
        false;
#endif
    // one network change at a time: the page's save, confirm and test, and a phone's whole setup (which holds it
    // for its test, trial and confirmation, a minute or two)
    std::mutex net_change_mu;
    int64_t last_net_apply_ms = -100000;   // when the page last started a network trial (link-net apply)
    const bool has_net =
#ifdef SL_LINK_HW
        true;
#else
        false;
#endif
    // Home Assistant (esphome_api.h): the node name is a host name that never changes (Home Assistant matches the
    // device by it and by the MAC): "echo-link-" and the MAC's last three bytes, as ESPHome's name_add_mac_suffix
    const std::string mac = iface_mac();
    std::string node = "echo-link-";
    for (size_t i = mac.size() >= 8 ? mac.size() - 8 : 0; i < mac.size(); i++)
        if (mac[i] != ':') node += static_cast<char>(tolower(static_cast<unsigned char>(mac[i])));
    auto ha_state = [&](uint32_t key) {
        EsphomeApi::State st;
        std::lock_guard<std::mutex> l(cfg_mu);
        switch (key) {
            case HK_INPUT: st.s = label_of(INPUT_CHOICES, cfg.input); break;
            case HK_PRIORITY: st.s = label_of(PRIORITY_CHOICES, cfg.auto_priority); break;
            case HK_LINE_OUT: st.s = label_of(LINE_OUT_CHOICES, cfg.line_out); break;
            case HK_LINE_LEVEL: st.f = static_cast<float>(cfg.line_out_level); break;
            case HK_MAX_VOLUME: st.f = static_cast<float>(cfg.max_volume); break;
            case HK_SUB_OUT: st.s = label_of(SUB_CHOICES, cfg.sub_out); break;
            case HK_SUB_XOVER: st.f = static_cast<float>(cfg.sub_crossover); break;
            case HK_SUB_LEVEL: st.f = static_cast<float>(cfg.sub_level); break;
            case HK_SUB_POLARITY: st.s = label_of(POLARITY_CHOICES, cfg.sub_polarity); break;
            case HK_MAINS_HP: st.b = cfg.mains_highpass; break;
            case HK_THRESHOLD: st.f = static_cast<float>(cfg.signal_threshold); break;
            case HK_HOLD: st.f = static_cast<float>(cfg.signal_hold); break;
            case HK_KNOB: st.f = static_cast<float>(cfg.knob_step); break;
            case HK_BUTTON: st.s = label_of(BUTTON_CHOICES, cfg.button); break;
            case HK_LED_BRIGHTNESS: st.f = static_cast<float>(cfg.led_brightness); break;
            case HK_LED_VOLUME: st.b = cfg.led_volume; break;
            case HK_LINE_IN: st.b = cfg.line_in; break;
            case HK_SIGNAL: st.b = status.signal; st.missing = !cap; break;
            case HK_STREAMING: st.b = status.streaming; st.missing = !cap; break;
            case HK_LEVEL: st.f = static_cast<float>(std::lround(status.level)); st.missing = !cap; break;
            case HK_CUR_INPUT: st.s = status.input == "RCA" ? "RCA" : status.input == "optical" ? "Optical"
                                     : status.input == "coax" ? "Coaxial" : "Off"; break;
            case HK_HEADPHONES: st.b = status.headphones; break;
            case HK_CONNECTION: st.s = status.iface == "wlan0" ? "Wi-Fi" : status.iface == "eth0" ? "Ethernet" : ""; st.missing = status.iface.empty(); break;
            case HK_WIFI_SIGNAL: st.f = static_cast<float>(status.wifi_signal); st.missing = status.iface != "wlan0" || !status.wifi_signal; break;
            case HK_SOC_TEMP: st.f = status.soc_temp; st.missing = std::isnan(status.soc_temp); break;
            default: st.missing = true;
        }
        return st;
    };
    // A settings change from the page, Home Assistant or the knob: checked, saved, applied by the main loop.  Under
    // cfg_mu; returns the error text ("" = taken) and whether the daemon restarts for it
    auto change_settings = [&](const std::map<std::string, std::string>& form, bool* restart_out) -> std::string {
        Settings t = cfg;
        std::string err;
        auto changed = settings_apply(t, form, &err);
        if (!err.empty()) return err;
        bool restart = false;
        for (auto& k : changed) restart |= Settings::needs_restart(k);
        if (!changed.empty()) {
            if (!settings_save(t, settings_path)) return "could not write settings.conf\n";
            cfg = t;
            cfg_changed.store(true);
            std::string list;
            for (auto& k : changed) list += " " + k;
            fprintf(stderr, "settings: changed%s\n", list.c_str());
            if (restart) restart_at.store(mono_ms() + 500);
        }
        if (restart_out) *restart_out = restart;
        return "";
    };
    std::unique_ptr<EsphomeApi> api;
    auto ha_command = [&](uint32_t key, const EsphomeApi::State& v) {
        std::map<std::string, std::string> form;
        auto num = [](float f) { return std::to_string(static_cast<int>(std::lround(f))); };
        switch (key) {
            case HK_INPUT: form["input"] = value_of(INPUT_CHOICES, v.s); break;
            case HK_PRIORITY: form["auto_priority"] = value_of(PRIORITY_CHOICES, v.s); break;
            case HK_LINE_OUT: form["line_out"] = value_of(LINE_OUT_CHOICES, v.s); break;
            case HK_LINE_LEVEL: form["line_out_level"] = num(v.f); break;
            case HK_MAX_VOLUME: form["max_volume"] = num(v.f); break;
            case HK_SUB_OUT: form["sub_out"] = value_of(SUB_CHOICES, v.s); break;
            case HK_SUB_XOVER: form["sub_crossover"] = num(v.f); break;
            case HK_SUB_LEVEL: form["sub_level"] = num(v.f); break;
            case HK_SUB_POLARITY: form["sub_polarity"] = value_of(POLARITY_CHOICES, v.s); break;
            case HK_MAINS_HP: form["mains_highpass"] = v.b ? "on" : "off"; break;
            case HK_THRESHOLD: form["signal_threshold"] = num(v.f); break;
            case HK_HOLD: form["signal_hold"] = num(v.f); break;
            case HK_KNOB: form["knob_step"] = num(v.f); break;
            case HK_BUTTON: form["button"] = value_of(BUTTON_CHOICES, v.s); break;
            case HK_LED_BRIGHTNESS: form["led_brightness"] = num(v.f); break;
            case HK_LED_VOLUME: form["led_volume"] = v.b ? "on" : "off"; break;
            case HK_LINE_IN: form["line_in"] = v.b ? "on" : "off"; break;
            case HK_RESTART:
                fprintf(stderr, "restart: asked by Home Assistant\n");
                restart_at.store(mono_ms() + 300);
                return;
            default: return;
        }
        std::string err;
        { std::lock_guard<std::mutex> l(cfg_mu); err = change_settings(form, nullptr); }
        if (!err.empty()) fprintf(stderr, "esphome: a command refused: %s", err.c_str());
        if (api) api->publish(key);      // the state Home Assistant shows: the new one, or the old one back
    };
    // The clock: Home Assistant's time sets it (from the API's thread); the main loop hands it back to ntpd when Home
    // Assistant has been gone a while (time_source auto)
    std::mutex time_mu;
    bool clock_by_ha = access(TIME_HA_FLAG, F_OK) == 0;     // (a restart keeps the hand-over)
    int64_t clock_set_at = 0;
    std::string tz_now;
    {
        FILE* f = fopen("/etc/localtime", "r");
        if (f) {
            char b[4096];
            size_t n = fread(b, 1, sizeof b, f);
            fclose(f);
            std::string z(b, n);
            size_t e = z.size() > 1 ? z.rfind('\n', z.size() - 2) : std::string::npos;
            if (z.rfind("TZif", 0) == 0 && e != std::string::npos) tz_now = z.substr(e + 1, z.size() - e - 2);
        }
    }
#ifdef SL_LINK_HW
    if (!tz_now.empty()) { setenv("TZ", tz_now.c_str(), 1); tzset(); }
#endif
    auto want_time = [&] {
        std::lock_guard<std::mutex> l(cfg_mu);
        return cfg.time_source != "ntp";
    };
    auto ha_time = [&](uint32_t epoch, const std::string& tz) {
#ifdef SL_LINK_HW
        // whole seconds, cut off where Home Assistant read its clock: half a second later on average
        timespec now{};
        clock_gettime(CLOCK_REALTIME, &now);
        double target = epoch + 0.5, have = now.tv_sec + now.tv_nsec / 1e9, diff = target - have;
        bool stepped = false;
        if (diff > 1.5 || diff < -1.5) {      // within that, its resolution says nothing
            timespec t{static_cast<time_t>(epoch), 500000000L};
            stepped = clock_settime(CLOCK_REALTIME, &t) == 0;
            if (!stepped) perror("clock: settime");
        }
        bool first;
        {
            std::lock_guard<std::mutex> l(time_mu);
            first = !clock_by_ha;
            if (first) {
                clock_by_ha = true;
                write_file(TIME_HA_FLAG, "", 0644);
                run_cmd({"/usr/bin/pkill", "-x", "ntpd"}, true);
            }
            clock_set_at = epoch;
        }
        if (first || stepped)
            fprintf(stderr, "clock: from Home Assistant%s (it was %+.1f s off)%s\n", stepped ? ", set" : "", -diff,
                    first ? "; ntpd stopped" : "");
        // (no hwclock: the Link has no RTC device the kernel can use; at boot the clock starts wherever lk left it)
        if (tz_rule_ok(tz)) {
            std::lock_guard<std::mutex> l(time_mu);
            if (tz != tz_now) {
                std::string z = tzif_from_posix(tz);
                if (write_file(TZ_SAVED, z, 0644) && write_file("/etc/localtime", z, 0644)) {
                    tz_now = tz;
                    setenv("TZ", tz.c_str(), 1);     // this process's local time too (status page)
                    tzset();
                    fprintf(stderr, "clock: timezone %s, from Home Assistant\n", tz.c_str());
                }
            }
        }
#else
        (void)epoch; (void)tz;
#endif
    };
    std::function<void()> mdns_esphome_txt;
    std::mutex mdns_txt_mu;   // mdns_esphome_txt is set after the API thread runs, which may call it (a new key)
    if (esphome_port) {
        EsphomeApi::Handlers ah;
        ah.device = [&] {
            EsphomeApi::Device d;
            d.node = node;
            { std::lock_guard<std::mutex> l(cfg_mu); d.friendly = cfg.name; }
            d.mac = mac;
            d.version = SENDSPIN_LINK_VERSION;
            d.model = "Echo Link";
            d.web_port = static_cast<uint16_t>(web_port);
            return d;
        };
        ah.entities = [has_hw = (bool)
#ifdef SL_LINK_HW
                       true
#else
                       false
#endif
        ] { return ha_entities(has_hw,
#ifdef SL_LINK_HW
                                                true
#else
                                                false
#endif
                                                ); };
        ah.state = ha_state;
        ah.command = ha_command;
        ah.sendspin_client_id = [&] { return client_id_str; };
        ah.pairing_token = [&] { return pairing_token_str; };
#ifdef SL_LINK_HW
        ah.want_time = want_time;
        ah.time = ha_time;
#endif
        api = std::make_unique<EsphomeApi>(static_cast<uint16_t>(esphome_port), state + "/esphome-key", ah);
        api->on_key_changed = [&] {   // set before the thread starts
            std::lock_guard<std::mutex> l(mdns_txt_mu);
            if (mdns_esphome_txt) mdns_esphome_txt();
        };
        if (!api->start()) api.reset();
    }
#ifdef SL_LINK_HW
    // The device for Home Assistant's zeroconf discovery: the node name as the instance, as ESPHome announces it
    if (api && announce) {
        std::string friendly;
        { std::lock_guard<std::mutex> l(cfg_mu); friendly = cfg.name; }
        std::string mac_plain;
        for (char ch : mac) if (ch != ':') mac_plain += static_cast<char>(tolower(static_cast<unsigned char>(ch)));
        auto txt = [&api, mac_plain, friendly] {
            // with a key Home Assistant asks for it when the device is added; without, it adds it and sets one
            return std::vector<std::string>{"mac=" + mac_plain, "friendly_name=" + friendly,
                                            std::string("version=") + EsphomeApi::ESPHOME_VERSION,
                                            "platform=sendspin-link", std::string("network=") + (net_iface() == "wlan0" ? "wifi" : "ethernet"),
                                            std::string(api->has_key() ? "api_encryption=" : "api_encryption_supported=") +
                                                EsphomeApi::NOISE_NAME};
        };
        int idx = announce->add({node, "_esphomelib._tcp", static_cast<uint16_t>(esphome_port), txt()});
        std::lock_guard<std::mutex> l(mdns_txt_mu);
        mdns_esphome_txt = [&announce, idx, txt] { announce->set_txt(idx, txt()); };
    }
#endif

    // Setting the Link up from a phone over Bluetooth (Improv): made below, after the page's handlers
    std::unique_ptr<Improv> improv;
    std::unique_ptr<BlePeripheral> ble;

    WebUi::Handlers wh;
    wh.password = [&] { std::lock_guard<std::mutex> l(cfg_mu); return cfg.web_password; };
    // The names the page may be opened by: the announced one, and during a trial the one on trial
    wh.host_names = [&] {
        std::vector<std::string> v{mdns_host};
        char h[256] = "";
        if (gethostname(h, sizeof h - 1) == 0 && h[0]) v.push_back(h);
        if (has_net) { NetworkSettings n; network_load(n, netconf); v.push_back(n.hostname); }
        return v;
    };
    wh.status_json = [&] {
        Status st;
        std::string nm;
        { std::lock_guard<std::mutex> l(cfg_mu); st = status; nm = cfg.name; }
        long pending = 0;
#ifdef SL_LINK_HW
        if (FILE* f = fopen("/run/link-net.pending", "r")) {
            long end = 0;
            if (fscanf(f, "%ld", &end) == 1) pending = end - uptime_s();
            fclose(f);
            if (pending < 0) pending = 0;
        }
#endif
        char fmt[48] = "";
        if (st.rate) snprintf(fmt, sizeof fmt, "%.1f kHz \u00b7 %u-bit", st.rate / 1000.0, st.bits);
        char lvl[16];
        snprintf(lvl, sizeof lvl, "%.1f", st.level);
        std::string j = "{";
        j += "\"version\":" + json_str(SENDSPIN_LINK_VERSION);
        j += ",\"name\":" + json_str(nm);
        j += ",\"hostname\":" + json_str(mdns_host);
        j += ",\"improv\":" + json_str(improv ? improv->status() : "off");
        j += ",\"ip\":" + json_str(sl::lan_ipv4_str());
        j += ",\"uptime\":" + std::to_string(uptime_s());
        j += std::string(",\"connected\":") + (st.connected ? "true" : "false");
        j += std::string(",\"synced\":") + (st.synced ? "true" : "false");
        j += std::string(",\"playing\":") + (st.playing ? "true" : "false");
        j += ",\"format\":" + json_str(fmt);
        j += ",\"volume\":" + std::to_string(st.volume);
        j += std::string(",\"muted\":") + (st.muted ? "true" : "false");
        j += ",\"input\":" + json_str(st.input);
        j += std::string(",\"signal\":") + (st.signal ? "true" : "false");
        j += std::string(",\"streaming\":") + (st.streaming ? "true" : "false");
        j += std::string(",\"level\":") + lvl;
        j += std::string(",\"headphones\":") + (st.headphones ? "true" : "false");
        j += ",\"delay_ms\":" + std::to_string(st.delay_ms);
        j += ",\"net_pending\":" + std::to_string(pending);
        j += ",\"iface\":" + json_str(st.iface);
        {
            timespec now{};
            clock_gettime(CLOCK_REALTIME, &now);
            std::lock_guard<std::mutex> l(time_mu);
            char text[48] = "";
            time_t secs = now.tv_sec;
            tm lt{};
            if (localtime_r(&secs, &lt)) strftime(text, sizeof text, "%Y-%m-%d %H:%M:%S %Z", &lt);
            j += ",\"clock_text\":" + json_str(text);
            j += ",\"clock\":" + std::to_string(static_cast<long long>(now.tv_sec)) + ",\"clock_source\":" + json_str(st.clock_source) +
                 ",\"clock_set\":" + std::to_string(static_cast<long long>(clock_set_at)) + ",\"tz\":" + json_str(tz_now);
        }
        if (std::string sys = system_json(); !sys.empty()) j += ",\"system\":" + sys;
        if (!std::isnan(st.soc_temp)) {
            char t[16];
            std::snprintf(t, sizeof t, "%.1f", st.soc_temp);
            j += std::string(",\"soc_temp\":") + t;
        }
        if (st.iface == "wlan0") {
            NetworkSettings n;
            network_load(n, netconf);
            j += ",\"wifi_ssid\":" + json_str(n.wifi_ssid) + ",\"wifi_signal\":" + std::to_string(st.wifi_signal) +
                 ",\"wifi_security\":" + json_str(st.wifi_security);
        }
        j += std::string(",\"ha_api\":") + (api ? "true" : "false");
        if (api) {
            j += std::string(",\"ha_key\":") + (api->has_key() ? "true" : "false");
            j += ",\"ha_clients\":" + std::to_string(api->connected());
            j += ",\"ha_node\":" + json_str(node);
        }
        return j + "}";
    };
    wh.settings_json = [&] {
        std::string j = "{\"settings\":{";
        {
            std::lock_guard<std::mutex> l(cfg_mu);
            for (auto& [k, v] : settings_pairs(cfg)) {
                if (k == "web_password") continue;    // never sent back
                j += json_str(k) + ":" + json_str(v) + ",";
            }
            j += std::string("\"password_set\":") + (cfg.web_password.empty() ? "false" : "true");
        }
        j += "}";
        if (has_net) {
            NetworkSettings n;
            network_load(n, netconf);
            j += ",\"network\":{\"hostname\":" + json_str(n.hostname) + ",\"mode\":" +
                 json_str(n.address.empty() ? "dhcp" : "static") + ",\"address\":" + json_str(n.address) +
                 ",\"gateway\":" + json_str(n.gateway) + ",\"dns\":" + json_str(n.dns) + ",\"ntp\":" + json_str(n.ntp) +
                 ",\"connection\":" + json_str(n.connection) + ",\"wifi_ssid\":" + json_str(n.wifi_ssid) +
                 ",\"wifi_saved\":" + (n.wifi_ssid.empty() ? "false" : "true") +
                 ",\"wifi_open\":" + (!n.wifi_ssid.empty() && n.wifi_psk.empty() ? "true" : "false") +
                 ",\"wifi_wpa3\":" + (n.wifi_pass.empty() ? "false" : "true") +
                 ",\"wifi_country\":" + json_str(n.wifi_country) + "}";
        }
        // a reboot comes back into Linux where the kernel has kexec and link-down can use it (mainline kernel)
        bool reboot_returns = access("/sys/kernel/kexec_loaded", F_OK) == 0 && access("/data/sendspin-linux/mainline/kexec", X_OK) == 0;
        struct utsname un {};
        uname(&un);
        j += std::string(",\"caps\":{\"hw\":") + (has_hw ? "true" : "false") + ",\"network\":" + (has_net ? "true" : "false") +
             ",\"reboot_returns\":" + (reboot_returns ? "true" : "false") + ",\"kernel\":" + json_str(un.release) + "}";
        return j + "}";
    };
    wh.log_text = [&] { return read_tail(state + "/log", 65536); };
    wh.save_settings = [&](const std::map<std::string, std::string>& form) {
        bool restart = false;
        std::string err;
        { std::lock_guard<std::mutex> l(cfg_mu); err = change_settings(form, &restart); }
        if (!err.empty()) return "{\"ok\":false,\"errors\":" + json_str(err) + "}";
        if (api) api->publish_all();     // Home Assistant follows the page (outside cfg_mu: its states take it)
        return std::string("{\"ok\":true,\"restart\":") + (restart ? "true" : "false") + "}";
    };
    wh.forget_ha = [&]() -> std::string {
        if (!api) return "{\"ok\":false}";
        bool ok = api->forget_key();
        fprintf(stderr, "esphome: key forgotten from the settings page\n");
        return std::string("{\"ok\":") + (ok ? "true" : "false") + "}";
    };
    wh.save_network = [&](const std::map<std::string, std::string>& form) -> std::string {
        if (!has_net) return "{\"ok\":false,\"errors\":\"no network settings in this build\"}";
        std::unique_lock<std::mutex> nl(net_change_mu, std::try_to_lock);
        if (!nl.owns_lock()) return "{\"ok\":false,\"errors\":\"a phone is setting the network up: try again in a few minutes\"}";
        NetworkSettings n, before;
        network_load(n, netconf);
        before = n;
        std::string err;
        if (!network_apply(n, form, &err)) return "{\"ok\":false,\"errors\":" + json_str(err) + "}";
        if (network_pairs(n) == network_pairs(before)) return "{\"ok\":true,\"unchanged\":true}";
        // link-net makes the trial's marker atomically; the page sees it a moment after link-net starts, so a
        // second save in that moment is refused here too (the first's file is not yet moved into place)
        if (access("/run/link-net.pending", F_OK) == 0 || access("/run/link-net.reverting", F_OK) == 0 ||
            mono_ms() - last_net_apply_ms < 10000)
            return "{\"ok\":false,\"errors\":\"a change is already on trial: confirm it or wait for it to go back\"}";
        const std::string tmp = netconf + ".new";
        if (!conf_write(tmp, network_pairs(n), "the Link's network (link-net; the settings page writes this file)", 0600))
            return "{\"ok\":false,\"errors\":\"could not write the network settings\"}";
        fprintf(stderr, "network: trying %s\n", n.address.empty() ? "DHCP" : n.address.c_str());
        run_cmd({"/usr/local/bin/link-net", "apply", tmp}, false);
        last_net_apply_ms = mono_ms();
        // where to confirm from: a static address, or with DHCP the name announced now (a new host name is announced
        // only once confirmed: the player restarts under it then)
        std::string host = n.address.empty() ? mdns_host + ".local" : n.address.substr(0, n.address.find('/'));
        std::string url = "http://" + host + (web_port == 80 ? "" : ":" + std::to_string(web_port)) + "/";
        return "{\"ok\":true,\"url\":" + json_str(url) + ",\"confirm_within\":90,\"dhcp\":" +
               (n.address.empty() ? "true" : "false") + "}";
    };
    wh.confirm_network = [&]() -> std::string {
        if (!has_net) return "{\"ok\":false}";
        std::unique_lock<std::mutex> nl(net_change_mu, std::try_to_lock);
        if (!nl.owns_lock()) return "{\"ok\":false}";
        int rc = run_cmd({"/usr/local/bin/link-net", "confirm"}, true);
        return std::string("{\"ok\":") + (rc == 0 ? "true" : "false") + "}";
    };
    wh.restart = [&] { restart_at.store(mono_ms() + 300); return std::string("{\"ok\":true}"); };
    // Wi-Fi: networks in range, and a test join beside the active interface (link-net does both)
    wh.wifi_scan = [&]() -> std::string {
        if (!has_net) return "{\"ok\":false,\"errors\":\"no Wi-Fi in this build\"}";
        std::string j = "{\"ok\":true,\"networks\":[";
        bool first = true;
        for (const auto& l : wifi_scan_lines()) {
            j += std::string(first ? "" : ",") + "{\"signal\":" + std::to_string(l.signal) + ",\"freq\":" + std::to_string(l.freq) +
                 ",\"security\":" + json_str(l.security) + ",\"ssid\":" + json_str(l.ssid) + "}";
            first = false;
        }
        return j + "]}";
    };
    wh.wifi_test = [&](const std::map<std::string, std::string>& form) -> std::string {
        if (!has_net) return "{\"ok\":false,\"text\":\"no Wi-Fi in this build\"}";
        NetworkSettings n;
        network_load(n, netconf);
        std::map<std::string, std::string> f = form;
        f.erase("connection");
        std::string err;
        if (!network_apply(n, f, &err)) return "{\"ok\":false,\"text\":" + json_str(err) + "}";
        if (n.wifi_ssid.empty()) return "{\"ok\":false,\"text\":\"no network named\"}";
        std::unique_lock<std::mutex> nl(net_change_mu, std::try_to_lock);
        if (!nl.owns_lock()) return "{\"ok\":false,\"text\":\"a phone is setting the network up: try again in a few minutes\"}";
        std::string out = wifi_test_run(n);
        bool ok = out.rfind("ok ", 0) == 0;
        fprintf(stderr, "wifi: test of a network: %s\n", out.empty() ? "no answer" : out.c_str());
        return std::string("{\"ok\":") + (ok ? "true" : "false") + ",\"text\":" + json_str(out.empty() ? "no answer" : out.substr(ok ? 3 : 5)) + "}";
    };
    wh.reboot = [&]() -> std::string {
        if (!has_net) return "{\"ok\":false}";
        fprintf(stderr, "reboot: asked from the settings page\n");
        run_cmd({"/sbin/reboot"}, false);
        return "{\"ok\":true}";
    };
    std::unique_ptr<WebUi> web;
    if (web_port) {
        web = std::make_unique<WebUi>(static_cast<uint16_t>(web_port), wh);
        if (!web->start()) web.reset();
    }
#ifdef SL_LINK_HW
    if (has_net) {
        ImprovHooks ih;
        ih.enabled = [&] { std::lock_guard<std::mutex> l(cfg_mu); return cfg.improv; };
        // (tests: /run/sendspin-link.improv-offline makes the Link look offline to the setup alone)
        // set up: Home Assistant adopted the Link, the settings page has a password, or the Link has been on a
        // network (it is somebody's, and its music may need nothing else).  Only a Link that never had one is open to
        // any phone; a set-up Link takes a new network only with the action button.  The mark is kept on userdata:
        // the 10 s hold, which clears the password, does not reopen it
        const std::string been_online = state + "/been-online";
        ih.online = [been_online] {
            if (access("/run/sendspin-link.improv-offline", F_OK) == 0 || !sl::lan_online()) return false;
            if (access(been_online.c_str(), F_OK) != 0) {
                static bool told = false;
                int fd = ::open(been_online.c_str(), O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
                if (fd >= 0) { ::close(fd); fprintf(stderr, "improv: on a network: set up from now on (a phone needs the button)\n"); }
                else if (!told) {
                    // (userdata full or read-only: the Link stays open to any phone in an outage; said once)
                    told = true;
                    fprintf(stderr, "improv: could not mark the Link as having been online (%s)\n", strerror(errno));
                }
            }
            return true;
        };
        ih.set_up = [&, been_online] {
            if (api && api->has_key()) return true;
            if (access(been_online.c_str(), F_OK) == 0) return true;
            std::lock_guard<std::mutex> l(cfg_mu);
            return !cfg.web_password.empty();
        };
        { std::lock_guard<std::mutex> l(cfg_mu); ih.name = cfg.name; }
        ih.version = SENDSPIN_LINK_VERSION;
        ih.scan = [](std::vector<WifiNet>* nets) {
            for (const auto& l : wifi_scan_lines()) nets->push_back({l.ssid, l.signal, l.security != "open"});
            return true;
        };
        // A phone's network, saved as the page saves one: link-net's trial, confirmed only once the interface in use
        // has an address, else taken back at once.  Tested beside the active interface first when it can be (a wrong
        // password then costs nothing and says so); with Wi-Fi the interface in use, it cannot (one network at a time
        // on it): the trial alone tells.  DHCP: a static address belongs to the old network and could strand the Link
        ih.join = [&](const std::string& ssid, const std::string& pass, std::string* url, std::string* why) {
            std::unique_lock<std::mutex> nl(net_change_mu, std::try_to_lock);
            if (!nl.owns_lock()) { *why = "the settings page is changing the network"; return false; }
            NetworkSettings n;
            network_load(n, netconf);
            std::map<std::string, std::string> f{{"wifi_ssid", ssid}};
            if (pass.empty()) f["wifi_open"] = "on";
            else f["wifi_password"] = pass;
            std::string err;
            if (!network_apply(n, f, &err)) {
                while (!err.empty() && err.back() == '\n') err.pop_back();
                *why = err;
                return false;
            }
            if (n.connection == "ethernet") n.connection = "auto";   // a network sent for Wi-Fi is for Wi-Fi
            n.address.clear();
            n.gateway.clear();
            n.dns.clear();
            if (access("/run/link-net.pending", F_OK) == 0 || access("/run/link-net.reverting", F_OK) == 0) {
                *why = "a network change is on trial";
                return false;
            }
            if (net_iface() != "wlan0") {
                std::string out = wifi_test_run(n);
                fprintf(stderr, "wifi: test of the network a phone sent: %s\n", out.empty() ? "no answer" : out.c_str());
                if (out.rfind("ok ", 0) != 0) { *why = out.empty() ? "no answer" : out.rfind("fail ", 0) == 0 ? out.substr(5) : out; return false; }
            }
            const std::string tmp = netconf + ".phone";
            if (!conf_write(tmp, network_pairs(n), "the Link's network (link-net; the settings page writes this file)", 0600)) {
                *why = "could not write the network settings";
                return false;
            }
            fprintf(stderr, "network: trying the Wi-Fi network a phone sent\n");
            if (run_cmd({"/usr/local/bin/link-net", "apply", tmp}, true) != 0) {
                unlink(tmp.c_str());
                *why = "a network change is on trial";
                return false;
            }
            std::string out = run_capture({"/usr/local/bin/link-net", "online", "60"}, 75);
            while (!out.empty() && (out.back() == '\n' || out.back() == ' ')) out.pop_back();
            fprintf(stderr, "network: the phone's network: %s\n", out.empty() ? "no answer" : out.c_str());
            if (out.rfind("ok ", 0) != 0 || run_cmd({"/usr/local/bin/link-net", "confirm"}, true) != 0) {
                run_cmd({"/usr/local/bin/link-net", "revert"}, true);
                fprintf(stderr, "network: back to the previous settings\n");
                *why = out.rfind("fail ", 0) == 0 ? out.substr(5) : out.empty() ? "no answer" : "the trial ended before it was confirmed";
                return false;
            }
            // "ok <iface> <ip>": where the settings page is now
            const std::string ip = out.substr(out.rfind(' ') + 1);
            *url = "http://" + ip + (web_port == 80 ? "" : ":" + std::to_string(web_port)) + "/";
            return true;
        };
        improv = std::make_unique<Improv>(ih);
        ble = std::make_unique<BlePeripheral>(improv->gatt());
        ble->on_connection = [&improv](bool up) { improv->on_connection(up); };
        ble->on_heard = [&improv] { improv->on_heard(); };
        if (const char* t = getenv("SL_IMPROV_TIMES")) improv->set_times(t);
        ble->off_if_left_on();
        improv->start(ble.get());
    }
#endif
    auto next_status = std::chrono::steady_clock::time_point{};
    auto next_clock_check = std::chrono::steady_clock::time_point{};
    auto ha_seen = std::chrono::steady_clock::now();        // (a restart with the clock Home Assistant's: grace first)
    constexpr auto HA_GONE = std::chrono::minutes(10);
    Status told;                     // what Home Assistant was last sent of the status
    bool told_any = false;
    auto level_told_at = std::chrono::steady_clock::time_point{};
    auto signal_told_at = std::chrono::steady_clock::time_point{};
    int signal_told = 0;
    auto temp_told_at = std::chrono::steady_clock::time_point{};
    float temp_told = NAN;
    auto next_host_check = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    if (!server.empty()) client.connect_to(server);
    if (cap && !cap->start()) fprintf(stderr, "capture: not available, the source role reports no signal\n");

    bool present = false, was_linked = false;
    bool ever_connected = false;                       // since start: the cycle below is for a lost connection
    std::chrono::steady_clock::time_point lost_since{}, next_cycle{};
    int cycles = 0;
    auto last_log = std::chrono::steady_clock::now();
    while (!g_quit.load()) {
        client.loop();
        if (int64_t at = restart_at.load(); at && mono_ms() >= at) {
            fprintf(stderr, "restarting for new settings\n");
            break;
        }
        int knob_step_now = 2;
        std::string button_now = "play_pause";
#ifdef SL_LINK_HW
        // the Wi-Fi signal and security fork iw and wpa_cli: read here, outside the settings lock (a slow wpa_cli
        // must not hold up the page), with the status's 250 ms cadence and at most every 5 s
        static auto wifi_read_at = std::chrono::steady_clock::time_point{};
        static std::string wifi_iface_was, wifi_sec_now, iface_now;
        static int wifi_sig_now = 0;
        if (auto tnow = std::chrono::steady_clock::now(); tnow >= next_status) {
            iface_now = net_iface();
            if (iface_now != "wlan0") { wifi_sig_now = 0; wifi_sec_now.clear(); }
            else if (wifi_iface_was != "wlan0" || tnow - wifi_read_at >= std::chrono::seconds(5)) {
                wifi_sig_now = wifi_signal();
                wifi_sec_now = wifi_security();
                wifi_read_at = tnow;
            }
            wifi_iface_was = iface_now;
        }
#endif
        {
            std::lock_guard<std::mutex> l(cfg_mu);
            knob_step_now = cfg.knob_step;
            button_now = cfg.button;
            if (cfg_changed.exchange(false)) {
#ifdef SL_LINK_HW
                apply_hw(cfg);
                BassConfig bc;
                bc.sub = cfg.sub_out == "off" ? BassConfig::OFF : cfg.sub_out == "full" ? BassConfig::FULL : BassConfig::LOWPASS;
                bc.crossover_hz = cfg.sub_crossover;
                bc.level_db = cfg.sub_level;
                bc.invert = cfg.sub_polarity == "inverted";
                bc.mains_highpass = cfg.mains_highpass;
                alsa->set_bass(bc);
                hw.set_bass(bc);   // the sub's level and the filtered paths' pad on the DAC (crossover.h)
#endif
                if (cap) { cap->set_threshold(cfg.signal_threshold); cap->set_absent_hold_ms(cfg.signal_hold * 1000u); }
            }
            if (auto now = std::chrono::steady_clock::now(); now >= next_status) {
                next_status = now + std::chrono::milliseconds(250);
                status.connected = client.is_connected();
                status.synced = client.is_time_synced();
                status.playing = player_listener.playing();
                status.rate = status.playing ? player_listener.rate.load() : 0;
                status.bits = player_listener.bits.load();
                status.volume = player_listener.vol.load();
                status.muted = player_listener.muted.load();
                status.delay_ms = player.get_output_delay_ms();
                if (cap) { status.signal = cap->signal_present(); status.level = cap->level_dbfs(); status.streaming = cap->streaming(); }
#ifdef SL_LINK_HW
                status.input = cap ? LinkHw::name(hw.input()) : "off";
                status.headphones = hw.headphones();
#endif
#ifdef SL_LINK_HW
                { std::lock_guard<std::mutex> tl(time_mu); status.clock_source = clock_by_ha ? "Home Assistant" : "NTP"; }
                status.iface = iface_now;
                status.wifi_signal = wifi_sig_now;
                status.wifi_security = wifi_sec_now;
                status.soc_temp = soc_temp();
#endif
            }
        }
#ifdef SL_LINK_HW
        // The clock's hand-over (time_source): ntp keeps ntpd; ha never runs it; auto takes Home Assistant's time while
        // a keyed connection is there and gives the clock back to ntpd when none was for HA_GONE
        if (auto now = std::chrono::steady_clock::now(); now >= next_clock_check) {
            next_clock_check = now + std::chrono::seconds(5);
            std::string mode;
            { std::lock_guard<std::mutex> l(cfg_mu); mode = cfg.time_source; }
            if (api && api->keyed_connected() > 0) ha_seen = now;
            bool back_to_ntp = false;
            {
                std::lock_guard<std::mutex> l(time_mu);
                if (mode == "ha" && access(TIME_HA_FLAG, F_OK) != 0) {
                    write_file(TIME_HA_FLAG, "", 0644);        // before Home Assistant's first answer too
                    run_cmd({"/usr/bin/pkill", "-x", "ntpd"}, true);
                    fprintf(stderr, "clock: Home Assistant only, ntpd stopped\n");
                }
                if (clock_by_ha && (mode == "ntp" || (mode == "auto" && now - ha_seen > HA_GONE))) {
                    clock_by_ha = false;
                    back_to_ntp = true;
                }
                if (mode == "ntp" && access(TIME_HA_FLAG, F_OK) == 0) back_to_ntp = true;
            }
            if (back_to_ntp) {
                unlink(TIME_HA_FLAG);
                fprintf(stderr, "clock: back to NTP (%s)\n", mode == "ntp" ? "the setting" : "Home Assistant gone");
                run_cmd({"/usr/local/bin/link-net", "ntp"}, false);
            }
        }
#endif
        if (api) {
            // Status changes to Home Assistant (outside cfg_mu: the states take it).  The level at most every 10 s
            // and only by a whole dB or more: it moves all the time, and Home Assistant records every state
            std::vector<uint32_t> keys;
            Status st;
            { std::lock_guard<std::mutex> l(cfg_mu); st = status; }
            auto now = std::chrono::steady_clock::now();
            if (!told_any || st.signal != told.signal) keys.push_back(HK_SIGNAL);
            if (!told_any || st.streaming != told.streaming) keys.push_back(HK_STREAMING);
            if (!told_any || st.input != told.input) keys.push_back(HK_CUR_INPUT);
            if (!told_any || st.headphones != told.headphones) keys.push_back(HK_HEADPHONES);
            if (!told_any || st.iface != told.iface) {
                keys.push_back(HK_CONNECTION);
                keys.push_back(HK_WIFI_SIGNAL);
                if (told_any) { std::lock_guard<std::mutex> l(mdns_txt_mu); if (mdns_esphome_txt) mdns_esphome_txt(); }     // its network= follows (ethernet, wifi)
            }
            else if (now - signal_told_at >= std::chrono::seconds(30) && std::abs(st.wifi_signal - signal_told) >= 2) {
                keys.push_back(HK_WIFI_SIGNAL);
                signal_told_at = now;
                signal_told = st.wifi_signal;
            }
            // the temperature: at most every 30 s, on a change of 1 °C
            if (!std::isnan(st.soc_temp) && (!told_any || std::isnan(temp_told) ||
                (now - temp_told_at >= std::chrono::seconds(30) && std::fabs(st.soc_temp - temp_told) >= 1.0f))) {
                keys.push_back(HK_SOC_TEMP);
                temp_told_at = now;
                temp_told = st.soc_temp;
            }
            if (now - level_told_at >= std::chrono::seconds(10) && std::lround(st.level) != std::lround(told.level)) {
                keys.push_back(HK_LEVEL);
                level_told_at = now;
                told.level = st.level;
            }
            float level = told.level;
            told = st;
            told.level = level;
            told_any = true;
            for (uint32_t k : keys) api->publish(k);
        }
#ifdef SL_LINK_HW
        // The host name changed (a network change confirmed, or reverted back): start again, for the mDNS name
        if (auto now = std::chrono::steady_clock::now(); now >= next_host_check) {
            next_host_check = now + std::chrono::seconds(5);
            // the main loop's heartbeat for link-alive (the uptime second: the wall clock jumps when it is set)
            if (FILE* f = fopen("/run/sendspin-link.alive.tmp", "w")) {
                fprintf(f, "%ld\n", uptime_s());
                fclose(f);
                rename("/run/sendspin-link.alive.tmp", "/run/sendspin-link.alive");
            }
            if (access("/run/link-net.pending", F_OK) != 0 && access("/run/link-net.reverting", F_OK) != 0) {
                NetworkSettings n;
                n.hostname = mdns_host;
                network_load(n, netconf);
                if (n.hostname != mdns_host) {
                    fprintf(stderr, "network: host name now %s, restarting\n", n.hostname.c_str());
                    break;
                }
            }
        }
#else
        (void)next_host_check;
#endif
#ifdef SL_LINK_HW
        if (hw.poll_input() && verbose) fprintf(stderr, "input: now %s\n", LinkHw::name(hw.input()));
        if (int d = hw.take_knob()) {
            int v = static_cast<int>(player_listener.vol.load()) + d * knob_step_now;
            v = v < 0 ? 0 : v > 100 ? 100 : v;
            player_listener.vol.store(static_cast<uint8_t>(v));
            player_listener.volume(static_cast<uint8_t>(v), player_listener.muted.load());
            player.update_volume(static_cast<uint8_t>(v));     // the server's view of this player follows
            hw.leds_volume(static_cast<uint8_t>(v));
        }
        if (player_listener.shown.exchange(false)) {
            hw.leds_volume(player_listener.vol.load(), false);   // the server's change: after a flourish
        }
        // "connected" once a server session is up and its clock synced (the rising edge: once a connection; a
        // first try keyed to the time bursts fired again with every burst a minute apart)
        if (bool linked = client.is_connected() && client.is_time_synced(); linked != was_linked) {
            was_linked = linked;
            if (linked) hw.leds_connected();
        }
        // Music Assistant dials the Link.  A connection that dropped without a goodbye (the network, not either end)
        // and carried no playback is a finished session to aiosendspin: it does not redial, and mDNS updates for the
        // same service stay blocked until the service is removed and added again.  So while no server is connected
        // the Sendspin service is withdrawn and announced again, 5 s after the drop, then 1, 2 and 5 min apart and
        // every 5 min after that.  An unpair in Music Assistant stays: its block outlives a removal.  (2026-12-10:
        // with the Link cut off from MA for 15 min, MA never came back until this)
        // The same holds across a restart of the daemon or the Link (a crash, a power cut, a kexec reboot: MA saw the
        // old connection drop with code 1006 and ignored the new announcement), so a start with no server after 20 s
        // runs the same cycle.  On a normal start MA dials within seconds of the first announcement.
        if (announce) {
            auto now = std::chrono::steady_clock::now();
            if (client.is_connected()) {
                ever_connected = true;
                lost_since = {};
                cycles = 0;
            } else if (lost_since == std::chrono::steady_clock::time_point{}) {
                lost_since = now;
                next_cycle = now + std::chrono::seconds(ever_connected ? 5 : 20);
            } else if (now >= next_cycle) {
                static constexpr int GAP_S[] = {60, 120, 300};
                announce->cycle(0);
                next_cycle = now + std::chrono::seconds(GAP_S[cycles < 2 ? cycles : 2]);
                cycles++;
            }
        }
        // The recovery: the action button held 10 s (the ring fills from 3 s) resets the network to DHCP and
        // "automatic" and clears the settings page's password, for a Link stranded by its settings
        if (int held = hw.held_ms(); held >= 3000) hw.leds_hold(held, 10000);
        if (hw.take_long_hold(10000)) {
            fprintf(stderr, "button: held 10 s: network reset to DHCP and automatic, settings page password cleared\n");
            {
                std::lock_guard<std::mutex> l(cfg_mu);
                change_settings({{"web_password", ""}}, nullptr);
            }
            run_cmd({"/usr/local/bin/link-net", "reset"}, false);
            hw.leds_reset_done();
        }
        // (tests: /run/sendspin-link.improv-press stands for a press while a phone waits; only root can make it)
        if (improv && access("/run/sendspin-link.improv-press", F_OK) == 0) {
            unlink("/run/sendspin-link.improv-press");
            fprintf(stderr, "button: a test press for the phone's setup: %s\n", improv->authorize() ? "taken" : "no phone waits");
        }
        for (int n = hw.take_presses(); n > 0; n--) {
            // a phone that waits for the button (setting up a Link that lost its network) takes the press
            if (improv && improv->authorize()) { fprintf(stderr, "button: taken for the phone's setup\n"); continue; }
            if (button_now == "mute") {
                bool m = !player_listener.muted.load();
                player_listener.muted.store(m);
                player_listener.volume(player_listener.vol.load(), m);
                player.update_muted(m);
                fprintf(stderr, "button: %s\n", m ? "mute" : "unmute");
            } else if (button_now == "play_pause") {
                bool pause = player_listener.playing();
                controller.send_command({.command = pause ? SendspinControllerCommand::PAUSE : SendspinControllerCommand::PLAY});
                fprintf(stderr, "button: %s\n", pause ? "pause" : "play");
            }
        }
        if (improv) {
            hw.leds_setup(improv->ring());
            if (improv->take_identify()) hw.leds_identify();
            if (improv->take_authorized()) hw.leds_authorized();
        }
        hw.leds_tick();
#else
        (void)controller;
#endif
        if (uint8_t v = player_listener.vol.load(); v != saved || vol_dirty) {
            if (v != saved) { saved = v; vol_dirty = true; vol_changed = std::chrono::steady_clock::now(); }
            else if (std::chrono::steady_clock::now() - vol_changed > std::chrono::seconds(2)) {
                volume_save(vol_path, v);
                vol_dirty = false;
            }
        }
        if (cap && source) {
            bool p = cap->signal_present();
            if (p != present) {
                present = p;
                source->set_signal(p ? SourceSignal::PRESENT : SourceSignal::ABSENT);
                fprintf(stderr, "source: signal %s (%.1f dBFS)\n", p ? "present" : "absent", cap->level_dbfs());
            }
            auto now = std::chrono::steady_clock::now();
            if (verbose && now - last_log > std::chrono::seconds(10)) {
                fprintf(stderr, "source: level %.1f dBFS\n", cap->level_dbfs());
                last_log = now;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    fprintf(stderr, "stopping\n");
    web.reset();                  // first: its status handler reads the setup's state
    if (improv) improv->stop();   // the radio off, before the link it uses goes
    ble.reset();
    improv.reset();
    api.reset();
    if (cap) cap->stop();
    client.stop();
#ifdef SL_LINK_HW
    if (alsa) alsa->close();
    hw.leds_setup(0);
    hw.leds_off();
#else
    host_out.close();
#endif
    return 0;
}
