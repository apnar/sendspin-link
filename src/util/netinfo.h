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

// The LAN address to announce and show (network order, 0 for none): the one on the active interface, else the first
// that is not the USB gadget.  The gadget (usb0, 192.168.7.2) has an address from the initramfs on and must never be
// announced: on Wi-Fi it sorts before wlan0, which is created later.  *ifindex and *name are set when found
uint32_t lan_ipv4(unsigned* ifindex = nullptr, std::string* name = nullptr);
std::string lan_ipv4_str();

// An interface's IPv6 addresses to announce and show: global scope (public and ULA), not temporary (privacy),
// deprecated, tentative or failed duplicate detection; at most four, from /proc/net/if_inet6
std::vector<std::array<uint8_t, 16>> ipv6_addrs(const std::string& iface);
std::string ipv6_str(const std::array<uint8_t, 16>& a);

// A network to be on (for the setup from a phone): an IPv4 address on Ethernet or Wi-Fi whose link has a carrier
bool lan_online();

// An interface's MAC as six bytes (false: none, or all zero)
bool mac(const std::string& iface, uint8_t out[6]);
// The Ethernet MAC ("AA:BB:CC:DD:EE:FF"): Home Assistant's unique id for the device and the end of its node name.
// eth0 on the Link; elsewhere the first interface with one; a fixed local address as the last resort
std::string device_mac();

long uptime_s();

// A listening TCP socket on every address of the port: IPv6 and IPv4 on one socket (IPV6_V6ONLY off), else IPv4
// alone where the system has no IPv6.  -1 and errno on failure
int listen_tcp(uint16_t port, int backlog);
// A peer's address as text: an IPv4 client of the dual-stack socket as plain IPv4 (not ::ffff:a.b.c.d)
std::string peer_str(const sockaddr_storage& sa);

}  // namespace sl::net
