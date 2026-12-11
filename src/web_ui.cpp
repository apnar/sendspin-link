// sendspin-link: the settings page's HTTP server (web_ui.h)
#include "web_ui.h"

#include "web_page.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <cctype>
#include <chrono>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace {

constexpr size_t MAX_HEADER = 8192;
constexpr size_t MAX_BODY = 16384;

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

int hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

std::string url_decode(const std::string& s) {
    std::string o;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '+') o += ' ';
        else if (s[i] == '%' && i + 2 < s.size() && hexval(s[i + 1]) >= 0 && hexval(s[i + 2]) >= 0) {
            o += static_cast<char>(hexval(s[i + 1]) * 16 + hexval(s[i + 2]));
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

std::string b64_decode(const std::string& in) {
    auto val = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+') return 62;
        if (c == '/') return 63;
        return -1;
    };
    std::string out;
    int buf = 0, bits = 0;
    for (char c : in) {
        int v = val(c);
        if (v < 0) break;   // '=' padding or junk: the end
        buf = (buf << 6) | v;
        bits += 6;
        if (bits >= 8) { bits -= 8; out += static_cast<char>((buf >> bits) & 0xff); }
    }
    return out;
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
                     : code == 405 ? "Method Not Allowed" : code == 413 ? "Payload Too Large" : "Error";
    char head[512];
    int n = std::snprintf(head, sizeof head,
                          "HTTP/1.0 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nCache-Control: no-store\r\n"
                          "X-Content-Type-Options: nosniff\r\nX-Frame-Options: DENY\r\n%sConnection: close\r\n\r\n",
                          code, text, type, body.size(), extra);
    if (send_all(fd, head, static_cast<size_t>(n))) send_all(fd, body.data(), body.size());
}

}  // namespace

WebUi::~WebUi() {
    run_.store(false);
    if (thread_.joinable()) thread_.join();
    if (listen_fd_ >= 0) ::close(listen_fd_);
}

bool WebUi::start() {
    listen_fd_ = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (listen_fd_ < 0) { perror("web: socket"); return false; }
    int one = 1;
    setsockopt(listen_fd_, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    sockaddr_in sa{};
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port_);
    sa.sin_addr.s_addr = htonl(INADDR_ANY);
    if (::bind(listen_fd_, reinterpret_cast<sockaddr*>(&sa), sizeof sa) || ::listen(listen_fd_, 8)) {
        std::fprintf(stderr, "web: port %u: %s\n", port_, std::strerror(errno));
        ::close(listen_fd_);
        listen_fd_ = -1;
        return false;
    }
    run_.store(true);
    thread_ = std::thread([this] { run(); });
    std::fprintf(stderr, "web: settings page on port %u\n", port_);
    return true;
}

void WebUi::run() {
    while (run_.load()) {
        pollfd p{listen_fd_, POLLIN, 0};
        if (poll(&p, 1, 250) <= 0) continue;
        int fd = ::accept4(listen_fd_, nullptr, nullptr, SOCK_CLOEXEC);
        if (fd < 0) continue;
        timeval tv{5, 0};   // sending; receiving has a deadline for the whole request (recv_by)
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
        serve(fd);
        ::close(fd);
    }
}

// recv with a deadline for the whole request: a client trickling a byte every few seconds is cut off too
static ssize_t recv_by(int fd, char* buf, size_t n, std::chrono::steady_clock::time_point deadline) {
    auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
    if (left <= 0) return -1;
    pollfd p{fd, POLLIN, 0};
    if (poll(&p, 1, static_cast<int>(left)) <= 0) return -1;
    return ::recv(fd, buf, n, MSG_DONTWAIT);
}

// The Host header names this device: an IPv4 or bracketed IPv6 literal, localhost, or one of the host names (also
// with .local); a trailing dot and the port ignored.  None at all (HTTP/1.0 tools) is accepted.
bool WebUi::host_ok(const std::string& host_hdr) const {
    std::string h = lower(host_hdr);
    if (h.empty()) return true;
    if (h[0] == '[') return h.find(']') != std::string::npos;          // [v6]:port
    if (size_t c = h.rfind(':'); c != std::string::npos) h.resize(c);
    if (!h.empty() && h.back() == '.') h.pop_back();
    in_addr a;
    if (inet_pton(AF_INET, h.c_str(), &a) == 1 || h == "localhost") return true;
    if (h_.host_names)
        for (std::string n : h_.host_names()) {
            n = lower(n);
            if (!n.empty() && (h == n || h == n + ".local")) return true;
        }
    return false;
}

void WebUi::serve(int fd) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    std::string req;
    char buf[2048];
    size_t head_end;
    while ((head_end = req.find("\r\n\r\n")) == std::string::npos) {
        if (req.size() > MAX_HEADER) { respond(fd, 413, "text/plain", "headers too large\n"); return; }
        ssize_t n = recv_by(fd, buf, sizeof buf, deadline);
        if (n <= 0) return;
        req.append(buf, static_cast<size_t>(n));
    }
    std::string head = req.substr(0, head_end), body = req.substr(head_end + 4);

    size_t eol = head.find("\r\n");
    if (eol == std::string::npos) eol = head.size();   // a request line and no headers (eol + 2 must not wrap)
    std::string line = head.substr(0, eol);
    size_t sp1 = line.find(' '), sp2 = line.find(' ', sp1 + 1);
    if (sp1 == std::string::npos || sp2 == std::string::npos) { respond(fd, 400, "text/plain", "bad request\n"); return; }
    std::string method = line.substr(0, sp1), path = line.substr(sp1 + 1, sp2 - sp1 - 1);
    if (size_t q = path.find('?'); q != std::string::npos) path.resize(q);

    std::map<std::string, std::string> hdr;
    for (size_t i = eol + 2; i < head.size();) {
        size_t e = head.find("\r\n", i);
        if (e == std::string::npos) e = head.size();
        std::string h = head.substr(i, e - i);
        if (size_t c = h.find(':'); c != std::string::npos) {
            size_t v = c + 1;
            while (v < h.size() && h[v] == ' ') v++;
            hdr[lower(h.substr(0, c))] = h.substr(v);
        }
        i = e + 2;
    }

    if (!host_ok(hdr.count("host") ? hdr["host"] : "")) { respond(fd, 421, "text/plain", "wrong host name\n"); return; }

    if (std::string pw = h_.password(); !pw.empty()) {
        std::string auth = hdr["authorization"], got;
        if (lower(auth.substr(0, 6)) == "basic ") {
            std::string cred = b64_decode(auth.substr(6));
            if (size_t c = cred.find(':'); c != std::string::npos) got = cred.substr(c + 1);
        }
        if (!same(got, pw)) {
            respond(fd, 401, "text/plain", "password needed\n", "WWW-Authenticate: Basic realm=\"sendspin-link\"\r\n");
            return;
        }
    }

    if (method == "GET") {
        if (path == "/" || path == "/index.html") respond(fd, 200, "text/html; charset=utf-8", WEB_PAGE);
        else if (path == "/api/status") respond(fd, 200, "application/json", h_.status_json());
        else if (path == "/api/settings") respond(fd, 200, "application/json", h_.settings_json());
        else if (path == "/api/log") respond(fd, 200, "text/plain; charset=utf-8", h_.log_text());
        else if (path == "/favicon.ico") respond(fd, 204, "text/plain", "");
        else respond(fd, 404, "text/plain", "not found\n");
        return;
    }
    if (method != "POST") { respond(fd, 405, "text/plain", "GET or POST\n"); return; }
    if (hdr["x-sendspin-link"] != "1") { respond(fd, 403, "text/plain", "missing X-Sendspin-Link header\n"); return; }

    size_t len = 0;
    if (auto it = hdr.find("content-length"); it != hdr.end()) len = std::strtoul(it->second.c_str(), nullptr, 10);
    if (len > MAX_BODY) { respond(fd, 413, "text/plain", "body too large\n"); return; }
    while (body.size() < len) {
        ssize_t n = recv_by(fd, buf, sizeof buf, deadline);
        if (n <= 0) return;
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
    else if (path == "/api/wifi/scan" && h_.wifi_scan) respond(fd, 200, "application/json", h_.wifi_scan());
    else if (path == "/api/wifi/test" && h_.wifi_test) respond(fd, 200, "application/json", h_.wifi_test(form));
    else respond(fd, 404, "text/plain", "not found\n");
}
