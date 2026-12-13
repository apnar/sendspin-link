// WPA2's key derivation (src/wpa_psk.cpp) against published test vectors: SHA-1 (FIPS 180-1 / RFC 3174) and the
// PSK from a passphrase (IEEE 802.11i-2004, Annex H.4)
#include <cstdio>
#include <string>

#include "wpa_psk.h"

static int fails = 0;
static void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++fails;
}

int main() {
    check(sha1_hex("abc") == "a9993e364706816aba3e25717850c26c9cd0d89d", "SHA-1 \"abc\"");
    check(sha1_hex("") == "da39a3ee5e6b4b0d3255bfef95601890afd80709", "SHA-1 of nothing");
    check(sha1_hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") ==
              "84983e441c3bd26ebaae4aa1f95129e5e54670f1",
          "SHA-1, two blocks");
    check(sha1_hex(std::string(1000000, 'a')) == "34aa973cd4c4daa4f61eeb2bdbad27316534016f", "SHA-1, a million a");
    check(wpa_psk_hex("password", "IEEE") == "f42c6fc52df0ebef9ebb4b90b38a5f902e83fe1b135a70e23aed762e9710a12e",
          "PSK: password / IEEE");
    check(wpa_psk_hex("ThisIsAPassword", "ThisIsASSID") ==
              "0dc0d6eb90555ed6419756b9a15ec3e3209b63df707dd508d14581f8982721af",
          "PSK: ThisIsAPassword / ThisIsASSID");
    check(wpa_psk_hex("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", std::string(32, 'Z')) ==
              "2d43d0dabfdd635377172efa1fc4b4b87dbfc4219193909ded9a7cfb89a3097b",
          "PSK: 63 characters / a 32-byte SSID (as Python's hashlib.pbkdf2_hmac gives it)");
    std::string key(64, 'a');
    check(wpa_psk_hex(key, "x") == key, "a 64-digit key passes through");
    std::printf(fails ? "%d failed\n" : "all passed\n", fails);
    return fails ? 1 : 0;
}
