// sendspin-link: the settings page's HTTP server (web_ui.h)
#include "web_ui.h"

#include "util/log.h"
#include "util/netinfo.h"

#include "util/text.h"

#include "web_page.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <cstring>
#include <string>

namespace {

constexpr size_t MAX_HEADER = 8192;
constexpr size_t MAX_BODY = 16384;
constexpr size_t MAX_UPLOAD = 64u << 20;   // a system bundle (about 20 MB today) or a player binary (2 MB)

std::string url_decode(const std::string& s) {
    std::string o;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '+') o += ' ';
        else if (s[i] == '%' && i + 2 < s.size() && sl::hex_digit(s[i + 1]) >= 0 && sl::hex_digit(s[i + 2]) >= 0) {
            o += static_cast<char>(sl::hex_digit(s[i + 1]) * 16 + sl::hex_digit(s[i + 2]));
            i += 2;
        } else o += s[i];
    }
    return o;
}

std::map<std::string, std::string> form_decode(const std::string& body) {
    std::map<std::string, std::string> kv;
    size_t i = 0;
    while (i < body.size()) {
        size_t amp = body.find('&', i);
        if (amp == std::string::npos) amp = body.size();
        std::string pair = body.substr(i, amp - i);
        size_t eq = pair.find('=');
        if (eq != std::string::npos) kv[url_decode(pair.substr(0, eq))] = url_decode(pair.substr(eq + 1));
        i = amp + 1;
    }
    return kv;
}

bool same(const std::string& a, const std::string& b) {   // without an early exit on the first difference
    unsigned char d = a.size() == b.size() ? 0 : 1;
    for (size_t i = 0; i < a.size(); i++) d |= static_cast<unsigned char>(a[i] ^ (i < b.size() ? b[i] : 0));
    return d == 0;
}

bool send_all(int fd, const char* p, size_t n) {
    while (n) {
        ssize_t w = ::send(fd, p, n, MSG_NOSIGNAL);
        if (w <= 0) return false;
        p += w;
        n -= static_cast<size_t>(w);
    }
    return true;
}

void respond(int fd, int code, const char* type, const std::string& body, const char* extra = "") {
    const char* text = code == 200 ? "OK" : code == 204 ? "No Content" : code == 400 ? "Bad Request"
                     : code == 401 ? "Unauthorized" : code == 403 ? "Forbidden" : code == 404 ? "Not Found"
                     : code == 429 ? "Too Many Requests"
                     : code == 405 ? "Method Not Allowed" : code == 413 ? "Payload Too Large"
                     : code == 421 ? "Misdirected Request" : code == 500 ? "Internal Server Error"
                     : code == 302 ? "Found" : code == 503 ? "Service Unavailable" : "Error";
    // (the page is one file with its script and style inline: nothing from elsewhere, no framing, no other target)
    static const char CSP[] = "Content-Security-Policy: default-src 'none'; script-src 'self' 'unsafe-inline'; "
                              "style-src 'self' 'unsafe-inline'; img-src 'self' data:; connect-src 'self'; "
                              "frame-ancestors 'none'; base-uri 'none'; form-action 'self'\r\n";
    char head[1024];
    int n = std::snprintf(head, sizeof head,
                          "HTTP/1.0 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nCache-Control: no-store\r\n"
                          "X-Content-Type-Options: nosniff\r\nX-Frame-Options: DENY\r\nReferrer-Policy: no-referrer\r\n"
                          "%s%sConnection: close\r\n\r\n",
                          code, text, type, body.size(), CSP, extra);
    if (n < 0 || n >= static_cast<int>(sizeof head)) return;
    if (send_all(fd, head, static_cast<size_t>(n))) send_all(fd, body.data(), body.size());
}

}  // namespace

static ssize_t recv_by(int fd, char* buf, size_t n, std::chrono::steady_clock::time_point deadline);

WebUi::~WebUi() {
    run_.store(false);
    wake_.wake();
    if (thread_.joinable()) thread_.join();
    if (listen_fd_ >= 0) ::close(listen_fd_);
    // slow requests still running: their scripts killed, their threads (which then answer at once) joined
    cancel_.cancel();
    std::lock_guard<std::mutex> l(slow_mu_);
    for (auto& s : slow_)
        if (s.t.joinable()) s.t.join();
}

void WebUi::finish(int fd) {
    // a request refused before its body was read (405, 413, 401 during an upload): closing with that body unread
    // sends a reset, which can destroy the answer before the client reads it.  The answer is sent, our side shut,
    // and what is left read and dropped (64 kB, 200 ms at most) before the close
    ::shutdown(fd, SHUT_WR);
    char sink[4096];
    const auto drain_end = std::chrono::steady_clock::now() + std::chrono::milliseconds(200);
    for (size_t got = 0; got < 65536;) {
        ssize_t r = recv_by(fd, sink, sizeof sink, drain_end);
        if (r <= 0) break;
        got += static_cast<size_t>(r);
    }
    ::close(fd);
}

bool WebUi::slow(int fd, std::function<std::string()> f, bool allow_slow) {
    if (!allow_slow) {
        respond(fd, 200, "application/json", f());
        return false;
    }
    std::lock_guard<std::mutex> l(slow_mu_);
    std::erase_if(slow_, [](Slow& s) {   // (finished ones joined)
        if (!s.done->load()) return false;
        if (s.t.joinable()) s.t.join();
        return true;
    });
    if (static_cast<int>(slow_.size()) >= SLOW_MAX) {
        respond(fd, 503, "text/plain", "the Link is busy with other requests: try again in a moment\n");
        return false;
    }
    auto done = std::make_shared<std::atomic<bool>>(false);
    slow_.push_back(Slow{std::thread([this, fd, f = std::move(f), done] {
                             std::string r;
                             {
                                 sl::proc::Cancel::Scope scope(&cancel_);
                                 try {
                                     r = f();
                                 } catch (const std::exception& e) {
                                     LOGW("web", "a request failed: %s", e.what());
                                     r = sl::json_fail("internal error");
                                 }
                             }
                             respond(fd, 200, "application/json", r);
                             finish(fd);
                             done->store(true);
                         }),
                         done});
    return true;
}

bool WebUi::start() {
    listen_fd_ = sl::net::listen_tcp(port_, 8);   // (IPv6 and IPv4)
    if (listen_fd_ < 0) {
        LOGW("web", "port %u: %s", port_, sl::log::err().c_str());
        return false;
    }
    run_.store(true);
    thread_ = std::thread([this] { run(); });
    LOGI("web", "settings page on port %u", port_);
    return true;
}

// recv with a deadline for the whole request: a client trickling a byte every few seconds is cut off too
static ssize_t recv_by(int fd, char* buf, size_t n, std::chrono::steady_clock::time_point deadline) {
    auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
    if (left <= 0) return -1;
    pollfd p{fd, POLLIN, 0};
    if (poll(&p, 1, static_cast<int>(left)) <= 0) return -1;
    return ::recv(fd, buf, n, MSG_DONTWAIT);
}

void WebUi::run() {
    while (run_.load()) {
        pollfd p[2] = {{listen_fd_, POLLIN, 0}, {wake_.fd(), POLLIN, 0}};
        if (poll(p, 2, wake_.timeout_ms()) <= 0 || !(p[0].revents & POLLIN)) continue;
        sockaddr_storage sa{};
        socklen_t sl = sizeof sa;
        int fd = ::accept4(listen_fd_, reinterpret_cast<sockaddr*>(&sa), &sl, SOCK_CLOEXEC);
        if (fd < 0) continue;
        const std::string peer = sl::net::peer_str(sa);
        const bool on_ap = sl::net::from_setup_ap(sa);   // (by where it came from: netinfo.h)
        timeval tv{5, 0};   // sending; receiving has a deadline for the whole request (recv_by)
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
        // a handler's exception (a bug) answers 500 and is logged, instead of ending the whole player
        bool handed = false;
        try {
            handed = serve(fd, peer, on_ap, true);
        } catch (const std::exception& e) {
            LOGW("web", "a request failed: %s", e.what());
            respond(fd, 500, "text/plain", "internal error\n");
        }
        if (!handed) finish(fd);
    }
}


// The Host header names this device: an IPv4 or bracketed IPv6 literal, localhost, or one of the host names (also
// with .local); a trailing dot and the port ignored.  None at all (HTTP/1.0 tools) is accepted.
bool WebUi::host_ok(const std::string& host_hdr) const {
    std::string h = sl::lower(host_hdr);
    if (h.empty()) return true;
    if (h[0] == '[') return h.find(']') != std::string::npos;          // [v6]:port
    if (size_t c = h.rfind(':'); c != std::string::npos) h.resize(c);
    if (!h.empty() && h.back() == '.') h.pop_back();
    in_addr a;
    if (inet_pton(AF_INET, h.c_str(), &a) == 1 || h == "localhost") return true;
    if (h_.host_names)
        for (std::string n : h_.host_names()) {
            n = sl::lower(n);
            if (!n.empty() && (h == n || h == n + ".local")) return true;
        }
    return false;
}

bool WebUi::serve(int fd, const std::string& peer, bool on_ap, bool allow_slow) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    std::string req;
    char buf[2048];
    size_t head_end;
    while ((head_end = req.find("\r\n\r\n")) == std::string::npos) {
        if (req.size() > MAX_HEADER) { respond(fd, 413, "text/plain", "headers too large\n"); return false; }
        ssize_t n = recv_by(fd, buf, sizeof buf, deadline);
        if (n <= 0) return false;
        req.append(buf, static_cast<size_t>(n));
    }
    std::string head = req.substr(0, head_end), body = req.substr(head_end + 4);

    size_t eol = head.find("\r\n");
    if (eol == std::string::npos) eol = head.size();   // a request line and no headers (eol + 2 must not wrap)
    std::string line = head.substr(0, eol);
    size_t sp1 = line.find(' '), sp2 = line.find(' ', sp1 + 1);
    if (sp1 == std::string::npos || sp2 == std::string::npos) { respond(fd, 400, "text/plain", "bad request\n"); return false; }
    std::string method = line.substr(0, sp1), path = line.substr(sp1 + 1, sp2 - sp1 - 1), query;
    if (size_t q = path.find('?'); q != std::string::npos) {
        query = path.substr(q + 1);
        path.resize(q);
    }

    std::map<std::string, std::string> hdr;
    for (size_t i = eol + 2; i < head.size();) {
        size_t e = head.find("\r\n", i);
        if (e == std::string::npos) e = head.size();
        std::string h = head.substr(i, e - i);
        if (size_t c = h.find(':'); c != std::string::npos) {
            size_t v = c + 1;
            while (v < h.size() && h[v] == ' ') v++;
            hdr[sl::lower(h.substr(0, c))] = h.substr(v);
        }
        i = e + 2;
    }

    if (!host_ok(hdr.count("host") ? hdr["host"] : "")) {
        // on the setup access point every name leads here (its DNS answers all of them with this address): a phone's
        // connectivity check is sent to the page, which it then opens as a captive portal.  Elsewhere a foreign name
        // is refused (DNS rebinding)
        if (on_ap) {
            respond(fd, 302, "text/plain", "the setup page\n",
                    (std::string("Location: http://") + sl::net::SETUP_AP_ADDR + "/\r\n").c_str());
            return false;
        }
        respond(fd, 421, "text/plain", "wrong host name\n");
        return false;
    }

    // The setup access point is an open network, reachable by anyone in range: there only the setup is served (the
    // page, its status, the scan and the join, whose button press is then the gate), and the settings while the page
    // has no password (they hold nothing secret then).  Everything else answers 403 there, with a password or
    // without: a password typed there would cross an open network in clear, and the owner has the LAN for the rest
    const std::string pw = h_.password();
    const bool setup_route = (method == "GET" && (path == "/" || path == "/index.html" || path == "/api/status" ||
                                                  path == "/favicon.ico" || (path == "/api/settings" && pw.empty()))) ||
                             (method == "POST" && (path == "/api/wifi/scan" || path == "/api/setup/join"));
    if (on_ap && !setup_route) {
        respond(fd, 403, "text/plain", "only the setup is open on the Link's setup network\n");
        return false;
    }
    if (!pw.empty() && !(on_ap && setup_route)) {
        std::string auth = hdr["authorization"], got;
        if (sl::lower(auth.substr(0, 6)) == "basic ") {
            std::string cred;
            if (!sl::b64_decode(sl::trim(auth.substr(6)), &cred)) cred.clear();
            if (size_t c = cred.find(':'); c != std::string::npos) got = cred.substr(c + 1);
        }
        // wrong passwords: five different ones within 5 minutes from one address lock the page for that address for
        // a minute (a request with none at all is a browser asking which one: not counted; the same wrong one again,
        // a tab still on an old password, counted once).  The server is one thread: no lock needed
        const auto now = std::chrono::steady_clock::now();
        const auto old = [now](const auto& f) { return now - f.first > std::chrono::minutes(5); };
        for (auto it = guards_.begin(); it != guards_.end();) {   // (addresses with nothing left to remember)
            std::erase_if(it->second.fails, old);
            if (it->second.fails.empty() && now >= it->second.locked_until) it = guards_.erase(it);
            else ++it;
        }
        // (keyed by the client's address, an IPv6 one by its /64, which one host has whole; when 64 are remembered a
        // new one shares one count with the rest, so new addresses cannot get round it)
        std::string key = peer;
        if (in6_addr a6{}; inet_pton(AF_INET6, peer.c_str(), &a6) == 1) {
            std::memset(a6.s6_addr + 8, 0, 8);
            char b[INET6_ADDRSTRLEN];
            if (inet_ntop(AF_INET6, &a6, b, sizeof b)) key = std::string(b) + "/64";
        }
        if (!guards_.count(key) && guards_.size() >= 64) key = "*";
        if (auto g = guards_.find(key); g != guards_.end() && now < g->second.locked_until) {
            respond(fd, 429, "text/plain", "too many wrong passwords: try again in a minute\n");
            return false;
        }
        if (!same(got, pw)) {
            if (!auth.empty()) {
                Guard& g = guards_[key];
                const size_t h = std::hash<std::string>{}(got);
                if (std::none_of(g.fails.begin(), g.fails.end(), [h](const auto& f) { return f.second == h; }))
                    g.fails.emplace_back(now, h);
                if (g.fails.size() >= 5) {
                    g.locked_until = now + std::chrono::minutes(1);
                    g.fails.clear();
                    LOGW("web", "five wrong passwords from %s: refused there for a minute", key.c_str());
                }
            }
            respond(fd, 401, "text/plain", "password needed\n", "WWW-Authenticate: Basic realm=\"sendspin-link\"\r\n");
            return false;
        }
    }

    if (method == "GET") {
        if (path == "/" || path == "/index.html") respond(fd, 200, "text/html; charset=utf-8", WEB_PAGE);
        else if (path == "/api/status") respond(fd, 200, "application/json", h_.status_json());
        else if (path == "/api/settings") respond(fd, 200, "application/json", h_.settings_json(on_ap));
        else if (path == "/api/log") respond(fd, 200, "text/plain; charset=utf-8", h_.log_text());
        else if (((path == "/api/backup" && h_.backup) || (path == "/api/diagnostics" && h_.diagnostics)) &&
                 hdr["x-sendspin-link"] != "1")
            respond(fd, 403, "text/plain", "missing X-Sendspin-Link header\n");
        else if (path == "/api/diagnostics" && h_.diagnostics)
            respond(fd, 200, "text/plain; charset=utf-8", h_.diagnostics(),
                    "Content-Disposition: attachment; filename=\"sendspin-link-diagnostics.txt\"\r\n");
        else if (path == "/api/backup" && h_.backup)
            respond(fd, 200, "text/plain; charset=utf-8", h_.backup(query == "secrets=1"),
                    "Content-Disposition: attachment; filename=\"sendspin-link-backup.txt\"\r\n");
        else if (path == "/favicon.ico") respond(fd, 204, "text/plain", "");
        else respond(fd, 404, "text/plain", "not found\n");
        return false;
    }
    if (method != "POST") { respond(fd, 405, "text/plain", "GET or POST\n"); return false; }
    if (hdr["x-sendspin-link"] != "1") { respond(fd, 403, "text/plain", "missing X-Sendspin-Link header\n"); return false; }

    size_t len = 0;
    if (auto it = hdr.find("content-length"); it != hdr.end()) len = std::strtoul(it->second.c_str(), nullptr, 10);
    if (path == "/api/update/upload" && h_.update_stage && !h_.update_upload_path.empty()) {
        upload(fd, len, body);
        return false;
    }
    if (len > MAX_BODY) { respond(fd, 413, "text/plain", "body too large\n"); return false; }
    while (body.size() < len) {
        ssize_t n = recv_by(fd, buf, sizeof buf, deadline);
        if (n <= 0) return false;
        body.append(buf, static_cast<size_t>(n));
    }
    body.resize(len);
    auto form = form_decode(body);

    if (path == "/api/settings") respond(fd, 200, "application/json", h_.save_settings(form));
    else if (path == "/api/network") respond(fd, 200, "application/json", h_.save_network(form));
    else if (path == "/api/network/confirm") respond(fd, 200, "application/json", h_.confirm_network());
    else if (path == "/api/restart") respond(fd, 200, "application/json", h_.restart());
    else if (path == "/api/reboot") respond(fd, 200, "application/json", h_.reboot());
    else if (path == "/api/esphome/forget" && h_.forget_ha) respond(fd, 200, "application/json", h_.forget_ha());
    else if (path == "/api/control" && h_.control) respond(fd, 200, "application/json", h_.control(form));
    else if (path == "/api/test-tone" && h_.test_tone) respond(fd, 200, "application/json", h_.test_tone());
    else if (path == "/api/bluetooth" && h_.bluetooth) respond(fd, 200, "application/json", h_.bluetooth(form));
    else if (path == "/api/wifi/scan" && h_.wifi_scan) return slow(fd, h_.wifi_scan, allow_slow);
    else if (path == "/api/wifi/test" && h_.wifi_test) return slow(fd, [this, form] { return h_.wifi_test(form); }, allow_slow);
    else if (path == "/api/setup/join" && h_.setup_join) respond(fd, 200, "application/json", h_.setup_join(form));
    else if (path == "/api/restore" && h_.restore) respond(fd, 200, "application/json", h_.restore(form));
    else if (path == "/api/factory-reset" && h_.factory_reset) respond(fd, 200, "application/json", h_.factory_reset(form));
    else if (path == "/api/ssh-keys" && h_.ssh_keys) respond(fd, 200, "application/json", h_.ssh_keys(form));
    else if (path == "/api/update/check" && h_.update_check) return slow(fd, h_.update_check, allow_slow);
    else if (path == "/api/update/install" && h_.update_install) respond(fd, 200, "application/json", h_.update_install(form));
    else if (path == "/api/update/rollback" && h_.update_rollback) respond(fd, 200, "application/json", h_.update_rollback());
    else respond(fd, 404, "text/plain", "not found\n");
    return false;
}

// A system bundle or a player binary as the body: straight into a file (not held in memory), 2 minutes for it all,
// then installed into the other slot (link-update)
void WebUi::upload(int fd, size_t len, const std::string& start) {
    if (len == 0 || len > MAX_UPLOAD) { respond(fd, 413, "text/plain", "a file of up to 64 MB\n"); return; }
    const std::string& path = h_.update_upload_path;
    int out = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0700);
    if (out < 0) { respond(fd, 500, "text/plain", "cannot write the upload\n"); return; }
    auto put = [out](const char* p, size_t n) {
        while (n) {
            ssize_t w = ::write(out, p, n);
            if (w <= 0) return false;
            p += w;
            n -= static_cast<size_t>(w);
        }
        return true;
    };
    size_t got = std::min(start.size(), len);
    bool ok = put(start.data(), got);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(2);
    char buf[16384];
    while (ok && got < len) {
        ssize_t n = recv_by(fd, buf, std::min(sizeof buf, len - got), deadline);
        if (n <= 0) { ok = false; break; }
        ok = put(buf, static_cast<size_t>(n));
        got += static_cast<size_t>(n);
    }
    ::close(out);
    if (!ok) {
        ::unlink(path.c_str());
        respond(fd, 400, "text/plain", "upload incomplete\n");
        return;
    }
    respond(fd, 200, "application/json", h_.update_stage(path));
}
