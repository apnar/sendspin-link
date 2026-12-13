// sendspin-link: WPA2's key from a passphrase (IEEE 802.11i: PBKDF2-HMAC-SHA1, the SSID as salt, 4096 rounds, 256
// bits), as wpa_passphrase makes it, so network.conf never needs the passphrase for WPA2 (WPA3 takes the passphrase
// itself, which is stored too).  Its own SHA-1: the daemon links no crypto library of its own; tests/wpa_psk_test
// checks it against the published test vectors
#pragma once

#include <string>

std::string wpa_psk_hex(const std::string& passphrase, const std::string& ssid);   // 64 hex digits
std::string sha1_hex(const std::string& data);                                     // (for the tests)
