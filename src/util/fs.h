// sendspin-link: small files (sysfs, /proc, /run, the state folder)
#pragma once

#include <cstddef>
#include <string>

namespace sl::fs {

// The first word of a file ("" when it cannot be read or is empty): sysfs values, /run markers
std::string read_word(const std::string& path);
// The first number in a file; dflt when there is none
long read_long(const std::string& path, long dflt = -1);
double read_double(const std::string& path, double dflt);
// A whole file, at most max bytes (false when it cannot be read)
bool read_all(const std::string& path, std::string* out, size_t max = 1 << 20);
// The last max bytes of a file, from the first whole line on ("" when there is none)
std::string read_tail(const std::string& path, size_t max);
// Atomically: a temporary file beside it (mode as given), synced, renamed over it.  False on any failure, the
// temporary file removed
bool write_atomic(const std::string& path, const std::string& data, unsigned mode);
bool exists(const std::string& path);

}  // namespace sl::fs
