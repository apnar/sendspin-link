// sendspin-link: WPA2's key from a passphrase (wpa_psk.h)
#include "wpa_psk.h"

#include <algorithm>
#include <cstring>

#include "util/text.h"

namespace {

// SHA-1 (FIPS 180-4), for WPA2's PBKDF2 only
struct Sha1 {
    uint32_t h[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
    uint8_t buf[64];
    size_t n = 0;
    uint64_t total = 0;
    static uint32_t rol(uint32_t x, int k) { return (x << k) | (x >> (32 - k)); }
    void block(const uint8_t* p) {
        uint32_t w[80];
        for (int i = 0; i < 16; i++) w[i] = uint32_t(p[4 * i]) << 24 | uint32_t(p[4 * i + 1]) << 16 | uint32_t(p[4 * i + 2]) << 8 | p[4 * i + 3];
        for (int i = 16; i < 80; i++) w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; i++) {
            uint32_t f, k;
            if (i < 20) { f = (b & c) | (~b & d); k = 0x5A827999; }
            else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1; }
            else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDC; }
            else { f = b ^ c ^ d; k = 0xCA62C1D6; }
            uint32_t t = rol(a, 5) + f + e + k + w[i];
            e = d; d = c; c = rol(b, 30); b = a; a = t;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
    }
    void update(const uint8_t* p, size_t len) {
        total += len;
        while (len) {
            size_t k = std::min(len, sizeof buf - n);
            std::memcpy(buf + n, p, k);
            n += k; p += k; len -= k;
            if (n == 64) { block(buf); n = 0; }
        }
    }
    void final(uint8_t out[20]) {
        uint64_t bits = total * 8;
        uint8_t pad = 0x80;
        update(&pad, 1);
        uint8_t z = 0;
        while (n != 56) update(&z, 1);
        uint8_t l[8];
        for (int i = 0; i < 8; i++) l[i] = static_cast<uint8_t>(bits >> (56 - 8 * i));
        update(l, 8);
        for (int i = 0; i < 5; i++) for (int j = 0; j < 4; j++) out[4 * i + j] = static_cast<uint8_t>(h[i] >> (24 - 8 * j));
    }
};

void hmac_sha1(const std::string& key, const uint8_t* msg, size_t len, uint8_t out[20]) {
    uint8_t k[64] = {}, ipad[64], opad[64], inner[20];
    if (key.size() > 64) { Sha1 s; s.update(reinterpret_cast<const uint8_t*>(key.data()), key.size()); s.final(k); }
    else std::copy(key.begin(), key.end(), k);
    for (int i = 0; i < 64; i++) { ipad[i] = k[i] ^ 0x36; opad[i] = k[i] ^ 0x5c; }
    Sha1 a; a.update(ipad, 64); a.update(msg, len); a.final(inner);
    Sha1 b; b.update(opad, 64); b.update(inner, 20); b.final(out);
}

}  // namespace

std::string sha1_hex(const std::string& data) {
    Sha1 s;
    s.update(reinterpret_cast<const uint8_t*>(data.data()), data.size());
    uint8_t out[20];
    s.final(out);
    return sl::hex_encode(std::string(reinterpret_cast<char*>(out), 20));
}

std::string wpa_psk_hex(const std::string& passphrase, const std::string& ssid) {
    if (passphrase.size() == 64) return passphrase;      // a key already
    uint8_t out[40];
    for (uint32_t blk = 1; blk <= 2; blk++) {             // two 20-byte blocks, 32 bytes kept
        std::string salt = ssid;
        salt += static_cast<char>(blk >> 24); salt += static_cast<char>(blk >> 16);
        salt += static_cast<char>(blk >> 8); salt += static_cast<char>(blk);
        uint8_t u[20], t[20];
        hmac_sha1(passphrase, reinterpret_cast<const uint8_t*>(salt.data()), salt.size(), u);
        std::memcpy(t, u, 20);
        for (int i = 1; i < 4096; i++) {
            hmac_sha1(passphrase, u, 20, u);
            for (int j = 0; j < 20; j++) t[j] ^= u[j];
        }
        std::memcpy(out + 20 * (blk - 1), t, 20);
    }
    return sl::hex_encode(std::string(reinterpret_cast<char*>(out), 32));
}
