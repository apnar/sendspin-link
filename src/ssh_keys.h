// sendspin-link: the SSH keys that may log in as root (dropbear's authorized_keys), for the settings page.  The file
// lives on userdata beside the rest of the unit's own state (/data/sendspin-link/config/ssh/authorized_keys; link-boot
// points the root at it), so both slots share it and an update leaves it alone.
//
// Only plain public keys go in from the page: a known type, its base64 (whose first field must name that type), and
// an optional comment of printable ASCII; no options (command=, from=, ...) and nothing on more than one line.  Lines
// already in the file that are not like that (written by hand) are kept and listed as they are, and can be removed.
#pragma once

#include <string>
#include <vector>

namespace sl::ssh {

inline constexpr size_t MAX_KEYS = 16;

struct Key {
    std::string type, blob, comment;   // blob: the base64 as given
};

// One line of the page's form into KEY: "" when it is a key that may go in, else why not
std::string parse(const std::string& line, Key* key);
// The file's key lines (blank lines and # comments left out), in order
std::vector<std::string> lines(const std::string& text);
// A key line's identity for the page: its key's base64 for a plain key, the whole line otherwise
std::string id_of(const std::string& line);
// For the page: [{"index":0,"type":...,"comment":...,"tail":...,"id":...}] (tail: the key's last characters, to tell
// keys apart; a line that is not a plain key: type "other", its start as the comment)
std::string list_json(const std::string& text);
// The file with LINE's key added, into *out: "" when done, else why not (a duplicate, too many, not a key)
std::string add(const std::string& text, const std::string& line, std::string* out);
// The file without its INDEX-th key line, which must still be the one with identity ID (the file may have changed
// since the page listed it), into *out: "" when done, else why not
std::string remove(const std::string& text, size_t index, const std::string& id, std::string* out);
// The most the file may hold for the page to edit it (a larger one is hand-written: edited by hand)
inline constexpr size_t MAX_FILE = 48 * 1024;

}  // namespace sl::ssh
