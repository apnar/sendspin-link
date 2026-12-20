// sendspin-link: what the daemon needs to know of the network and the system: the interface in use, the LAN address
// to announce, whether there is a network at all, the Ethernet MAC, the uptime
#pragma once

#include <sys/socket.h>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace sl::net {

// The interface link-net reports as in use (/run/link-net.iface: eth0, wlan0), else the default route's; "" for none
std::string active_iface();
// link-net's report alone ("" where link-net does not run: the PC build)
std::string linknet_iface();

// The setup access point (link-net ap start): the Link's address on it, its network (a /28: the Link .1, phones
// .2-.14) and its interface.  10.x, far from the 192.168.x.x a home LAN usually is.  link-net holds the same values
inline constexpr const char* SETUP_AP_ADDR = "10.94.173.1";
inline constexpr uint32_t SETUP_AP_NET = 0x0a5ead00, SETUP_AP_MASK = 0xfffffff0;   // 10.94.173.0/28 (host order)
inline constexpr const char* SETUP_AP_IFACE = "ap0";
// The USB gadget's network (the initramfs): a /30, the computer on the USB cable 10.217.46.1, the Link 10.217.46.2
inline constexpr const char* USB_ADDR = "10.217.46.2";

// Whether a client is on the setup access point, judged by where its connection came from, never by which of the
// Link's addresses it reached: Linux takes a packet for any of its addresses on any interface, so a phone on the
// access point can also open the USB gadget's address, or a static one left on an unplugged cable.  On it: while ap0
// is up, an IPv4 address in its network, or an IPv6 address with ap0's scope (link-net turns IPv6 off there; this
// holds anyway).  With ap0 down no client is on it (a LAN that holds those addresses is a LAN).
// (tests, the PC build only: SL_TEST_SETUP_AP_NET, an IPv4 network as a.b.c.d/n, stands for the access point's)
bool from_setup_ap(const sockaddr_storage& peer);

// The LAN address to announce and show (network order, 0 for none): the one on the active interface, else the first
// that is not the USB gadget.  The gadget (usb0, 10.217.46.2) has an address from the initramfs on and must never be
// announced: on Wi-Fi it sorts before wlan0, which is created later.  *ifindex and *name are set when found
uint32_t lan_ipv4(unsigned* ifindex = nullptr, std::string* name = nullptr, uint32_t* netmask = nullptr);
// Whether the LAN's network (the address above and its netmask) overlaps the setup access point's: two routes to the
// same addresses, so the access point must not run then
bool lan_overlaps_setup_ap();
std::string lan_ipv4_str();

// An interface's IPv6 addresses to announce and show: global scope (public and ULA), not temporary (privacy),
// deprecated, tentative or failed duplicate detection; at most four, from /proc/net/if_inet6
std::vector<std::array<uint8_t, 16>> ipv6_addrs(const std::string& iface);
std::string ipv6_str(const std::array<uint8_t, 16>& a);

// A network to be on (for the setup from a phone): an IPv4 address on Ethernet or Wi-Fi whose link has a carrier
bool lan_online();

// An interface's MAC as six bytes (false: none, or all zero)
bool mac(const std::string& iface, uint8_t out[6]);
// An IDME mac_addr value (12 hex digits; NULs and whitespace ignored, all zeros or all ones refused) as six bytes
bool parse_idme_mac(std::string v, uint8_t out[6]);
// The unit's own MAC: Ethernet's (a Link), else the IDME record's Wi-Fi MAC (an Echo Sub has no Ethernet), else
// wlan0's; false for none (the PC build)
bool unit_mac(uint8_t out[6]);
// The Ethernet MAC ("AA:BB:CC:DD:EE:FF"): Home Assistant's unique id for the device and the end of its node name.
// unit_mac(); on a PC the first interface with one; a fixed local address as the last resort
std::string device_mac();

long uptime_s();

// A listening TCP socket on every address of the port: IPv6 and IPv4 on one socket (IPV6_V6ONLY off), else IPv4
// alone where the system has no IPv6.  -1 and errno on failure
int listen_tcp(uint16_t port, int backlog);
// A peer's address as text: an IPv4 client of the dual-stack socket as plain IPv4 (not ::ffff:a.b.c.d)
std::string peer_str(const sockaddr_storage& sa);

}  // namespace sl::net
