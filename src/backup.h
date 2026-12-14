// sendspin-link: a backup of the settings as one text file (the settings page's Maintenance section), and its
// restore.
//
//   # sendspin-link backup: <version>, <player name>, <date>; unit <the Link's node name: echo-link-xxxxxx>
//   [settings]
//   input=auto
//   ...
//   [network]
//   HOSTNAME=echo-link
//   ...
//
// [settings] is settings.conf, [network] network.conf, in their own KEY=value form.  The secrets (the page's
// password, the Wi-Fi key and passphrase) are in it only when asked for; the page asks only when it has a password
// itself (so whoever can read the backup could already read the settings).  What a restore applies goes through the
// same checks as the page's own fields: [settings] through settings_apply, [network] turned into the page's form
// fields for network_apply, on trial like any network change.  Not in a backup: the device's identity (the
// Sendspin pairing, Home Assistant's key): a backup restored onto a second Link must not make it a twin, so a restore
// onto another unit than the one in the header keeps that Link's own player name, host name and address.  An empty
// secret (an open Wi-Fi network's key) is no secret: it is always in the backup.
#pragma once

#include <map>
#include <string>

#include "settings.h"

std::string backup_text(const Settings& s, const NetworkSettings* n, bool secrets, const std::string& version,
                        const std::string& date, const std::string& unit = "");

// The two sections' KEY=value pairs, and the header's unit ("" when it names none); false (with *err) for a file that
// is not a backup
bool backup_parse(const std::string& text, std::map<std::string, std::string>* settings,
                  std::map<std::string, std::string>* network, std::string* err, std::string* unit = nullptr);

// [network]'s pairs as the page's form fields (network_apply).  Wi-Fi: the passphrase, or the key, from the backup;
// an open network as such; with no secret in the backup, the saved key when it names the network the Link has now,
// else the Wi-Fi left as it is (*note says so)
std::map<std::string, std::string> backup_network_form(const std::map<std::string, std::string>& net,
                                                       const std::string& current_ssid, std::string* note);
