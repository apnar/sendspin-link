// sendspin-link: the SSH keys that may log in as root (ssh_keys.h)
#include "ssh_keys.h"

#include <cstdint>

#include "util/text.h"

namespace sl::ssh {

namespace {

constexpr const char* TYPES[] = {"ssh-ed25519", "ssh-rsa", "ecdsa-sha2-nistp256", "ecdsa-sha2-nistp384",
                                 "ecdsa-sha2-nistp521", "sk-ssh-ed25519@openssh.com",
                                 "sk-ecdsa-sha2-nistp256@openssh.com"};
constexpr size_t MAX_BLOB = 2048;     // an RSA key of 8192 bits is about 1400 characters
constexpr size_t MAX_COMMENT = 100;

int b64(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

// Standard base64 with its padding: the bytes, or false
bool decode(const std::string& s, std::string* out) {
    if (s.empty() || s.size() % 4) return false;
    out->clear();
    uint32_t acc = 0;
    int bits = 0;
    size_t pad = 0;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '=') {
            if (i < s.size() - 2) return false;
            pad++;
            continue;
        }
        if (pad) return false;
        int v = b64(s[i]);
        if (v < 0) return false;
        acc = (acc << 6) | static_cast<uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out->push_back(static_cast<char>((acc >> bits) & 0xff));
        }
    }
    return true;
}

std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

}  // namespace

std::string parse(const std::string& line, Key* key) {
    std::string l = trim(line);
    if (l.empty()) return "no key";
    if (l.find('\n') != std::string::npos) return "one key at a time, on one line";
    size_t sp = l.find(' ');
    if (sp == std::string::npos) return "not a public key (type, key, comment)";
    std::string type = l.substr(0, sp);
    bool known = false;
    for (const char* t : TYPES) known = known || type == t;
    if (!known) return "not a public key of a known type (ssh-ed25519, ssh-rsa, ecdsa-sha2-..., with no options)";
    std::string rest = trim(l.substr(sp + 1));
    size_t sp2 = rest.find(' ');
    std::string blob = rest.substr(0, sp2);
    std::string comment = sp2 == std::string::npos ? "" : trim(rest.substr(sp2 + 1));
    if (blob.size() > MAX_BLOB) return "the key is too long";
    std::string raw;
    if (!decode(blob, &raw)) return "the key is not valid base64";
    // the key's own first field: a 32-bit length and the type again
    if (raw.size() < 4) return "the key is cut short";
    uint32_t n = (static_cast<uint8_t>(raw[0]) << 24) | (static_cast<uint8_t>(raw[1]) << 16) |
                 (static_cast<uint8_t>(raw[2]) << 8) | static_cast<uint8_t>(raw[3]);
    if (n != type.size() || raw.compare(4, n, type) != 0) return "the key does not match its type";
    if (comment.size() > MAX_COMMENT) return "the comment is too long";
    for (char c : comment)
        if (c < 0x20 || c > 0x7e) return "the comment has characters other than plain ASCII";
    if (key) *key = Key{type, blob, comment};
    return "";
}

std::vector<std::string> lines(const std::string& text) {
    std::vector<std::string> v;
    size_t at = 0;
    while (at <= text.size()) {
        size_t nl = text.find('\n', at);
        std::string l = trim(text.substr(at, nl == std::string::npos ? std::string::npos : nl - at));
        if (!l.empty() && l[0] != '#') v.push_back(l);
        if (nl == std::string::npos) break;
        at = nl + 1;
    }
    return v;
}

std::string id_of(const std::string& line) {
    Key k;
    return parse(line, &k).empty() ? k.blob : trim(line);
}

std::string list_json(const std::string& text) {
    std::string out = "[";
    size_t i = 0;
    for (const std::string& l : lines(text)) {
        Key k;
        sl::Json j;
        j.add("index", i);
        if (parse(l, &k).empty())
            j.add("type", k.type).add("comment", k.comment).add("tail", k.blob.substr(k.blob.size() > 12 ? k.blob.size() - 12 : 0));
        else
            j.add("type", "other").add("comment", l.substr(0, 40)).add("tail", "");
        j.add("id", id_of(l));
        out += (i++ ? "," : "") + j.str();
    }
    return out + "]";
}

std::string add(const std::string& text, const std::string& line, std::string* out) {
    Key k;
    if (std::string why = parse(line, &k); !why.empty()) return why;
    std::vector<std::string> have = lines(text);
    if (have.size() >= MAX_KEYS) return "already " + std::to_string(MAX_KEYS) + " keys: remove one first";
    for (const std::string& l : have) {
        Key o;
        if (parse(l, &o).empty() && o.blob == k.blob) return "that key is in already";
    }
    std::string t = text;
    if (!t.empty() && t.back() != '\n') t += '\n';
    t += k.type + " " + k.blob + (k.comment.empty() ? "" : " " + k.comment) + "\n";
    *out = t;
    return "";
}

std::string remove(const std::string& text, size_t index, const std::string& id, std::string* out) {
    std::string t;
    size_t i = 0;
    bool found = false;
    size_t at = 0;
    while (at < text.size()) {
        size_t nl = text.find('\n', at);
        std::string raw = text.substr(at, nl == std::string::npos ? std::string::npos : nl - at);
        std::string l = trim(raw);
        bool key = !l.empty() && l[0] != '#';
        if (key && i++ == index) {
            if (id_of(l) != trim(id)) return "the keys have changed since the page listed them: reload it and try again";
            found = true;
        } else {
            t += raw + "\n";
        }
        if (nl == std::string::npos) break;
        at = nl + 1;
    }
    if (!found) return "no such key";
    *out = t;
    return "";
}

}  // namespace sl::ssh
