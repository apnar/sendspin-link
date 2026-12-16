// sendspin-link: text helpers (text.h)
#include "util/text.h"

#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace sl {

std::string lower(std::string s) {
    for (auto& c : s) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
    return s;
}

std::string upper(std::string s) {
    for (auto& c : s) if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 32);
    return s;
}

std::string clean_utf8(const std::string& s, size_t max) {
    std::string o;
    const auto* p = reinterpret_cast<const unsigned char*>(s.data());
    const size_t n = s.size();
    for (size_t i = 0; i < n;) {
        const unsigned char c = p[i];
        size_t len = c < 0x80 ? 1 : (c & 0xe0) == 0xc0 ? 2 : (c & 0xf0) == 0xe0 ? 3 : (c & 0xf8) == 0xf0 ? 4 : 0;
        bool ok = len > 0 && i + len <= n;
        uint32_t cp = len == 1 ? c : len == 2 ? c & 0x1f : len == 3 ? c & 0x0f : c & 0x07;
        for (size_t k = 1; ok && k < len; k++) {
            ok = (p[i + k] & 0xc0) == 0x80;
            cp = cp << 6 | (p[i + k] & 0x3f);
        }
        // overlong forms, surrogates and past U+10FFFF are not valid either
        if (ok && ((len == 2 && cp < 0x80) || (len == 3 && (cp < 0x800 || (cp >= 0xd800 && cp <= 0xdfff))) ||
                   (len == 4 && (cp < 0x10000 || cp > 0x10ffff))))
            ok = false;
        std::string piece;
        if (!ok) {
            piece = "\xef\xbf\xbd";
            len = 1;
        } else if (cp >= 0x20 && cp != 0x7f && !(cp >= 0x80 && cp < 0xa0)) {
            piece.assign(s, i, len);
        }
        if (o.size() + piece.size() > max) break;
        o += piece;
        i += len;
    }
    return o;
}

std::string trim(const std::string& s) {
    const char* ws = " \t\r\n\v\f";
    size_t a = s.find_first_not_of(ws);
    if (a == std::string::npos) return "";
    return s.substr(a, s.find_last_not_of(ws) + 1 - a);
}

int hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

namespace {
const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
}  // namespace

std::string hex_encode(const std::string& bytes) {
    static const char* d = "0123456789abcdef";
    std::string o;
    o.reserve(bytes.size() * 2);
    for (unsigned char c : bytes) {
        o += d[c >> 4];
        o += d[c & 15];
    }
    return o;
}

bool hex_decode(const std::string& hex, std::string* out) {
    if (hex.size() % 2) return false;
    std::string o;
    o.reserve(hex.size() / 2);
    for (size_t i = 0; i < hex.size(); i += 2) {
        int a = hex_digit(hex[i]), b = hex_digit(hex[i + 1]);
        if (a < 0 || b < 0) return false;
        o += static_cast<char>(a * 16 + b);
    }
    *out = std::move(o);
    return true;
}

std::string b64_encode(const std::string& bytes) {
    const auto* d = reinterpret_cast<const uint8_t*>(bytes.data());
    const size_t n = bytes.size();
    std::string o;
    for (size_t i = 0; i < n; i += 3) {
        uint32_t v = static_cast<uint32_t>(d[i]) << 16 | (i + 1 < n ? static_cast<uint32_t>(d[i + 1]) << 8 : 0) |
                     (i + 2 < n ? d[i + 2] : 0);
        o += B64[v >> 18 & 63];
        o += B64[v >> 12 & 63];
        o += i + 1 < n ? B64[v >> 6 & 63] : '=';
        o += i + 2 < n ? B64[v & 63] : '=';
    }
    return o;
}

bool b64_decode(const std::string& in, std::string* out) {
    uint32_t buf = 0;
    int bits = 0;
    size_t i = 0, sym = 0;
    std::string o;
    o.reserve(in.size());   // (no reallocation: a key decoded here leaves no copy behind)
    for (; i < in.size(); i++) {
        const char c = in[i];
        const char* q = c ? std::strchr(B64, c) : nullptr;
        if (!q) break;
        sym++;
        buf = buf << 6 | static_cast<uint32_t>(q - B64);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            o += static_cast<char>(buf >> bits & 0xff);
        }
    }
    // then only the padding a whole group needs, and line ends
    size_t pad = 0;
    while (i < in.size() && in[i] == '=') { pad++; i++; }
    while (i < in.size() && (in[i] == '\n' || in[i] == '\r')) i++;
    if (i != in.size() || sym % 4 == 1 || (pad && (sym + pad) % 4 != 0) || pad > 2) return false;
    *out = std::move(o);
    return true;
}

bool parse_long(const std::string& s, long* out, int base) {
    std::string t = trim(s);
    if (t.empty()) return false;
    char* end = nullptr;
    errno = 0;
    long v = std::strtol(t.c_str(), &end, base);
    if (errno || end != t.c_str() + t.size()) return false;
    *out = v;
    return true;
}

long to_long(const std::string& s, long dflt) {
    long v;
    return parse_long(s, &v) ? v : dflt;
}

double to_double(const std::string& s, double dflt) {
    std::string t = trim(s);
    if (t.empty()) return dflt;
    char* end = nullptr;
    errno = 0;
    double v = std::strtod(t.c_str(), &end);
    return errno || end != t.c_str() + t.size() ? dflt : v;
}

std::vector<std::string> words(const std::string& s) {
    std::vector<std::string> v;
    size_t i = 0;
    while ((i = s.find_first_not_of(" \t\r\n", i)) != std::string::npos) {
        size_t e = s.find_first_of(" \t\r\n", i);
        v.push_back(s.substr(i, e == std::string::npos ? std::string::npos : e - i));
        i = e;
    }
    return v;
}

std::string json_str(const std::string& s) {
    std::string o = "\"";
    for (unsigned char c : s) {
        switch (c) {
            case '"': o += "\\\""; break;
            case '\\': o += "\\\\"; break;
            case '\n': o += "\\n"; break;
            case '\r': o += "\\r"; break;
            case '\t': o += "\\t"; break;
            default:
                if (c < 0x20) {
                    char b[8];
                    std::snprintf(b, sizeof b, "\\u%04x", c);
                    o += b;
                } else {
                    o += static_cast<char>(c);
                }
        }
    }
    return o + "\"";
}

}  // namespace sl
