// sendspin-link: the log (stderr; sendspin-link-run keeps it in the state folder's log, the settings page shows it).
// A line: the time (the wall clock once it is set, else "+" and seconds since boot), the level, the part, the text:
//   12-13 14:12:20.123 I esphome: client connected
// sendspin-cpp's own lines ("W connection: ...") carry no time.
#pragma once

#include <mutex>
#include <string>

namespace sl::log {

enum Level { ERROR = 0, WARN = 1, INFO = 2, DEBUG = 3 };

void set_level(Level l);       // lines above it are dropped (default INFO; -v: DEBUG)
bool enabled(Level l);
void write(Level l, const char* tag, const char* fmt, ...) __attribute__((format(printf, 3, 4)));

// The process's timezone: held around localtime_r and around a change of TZ (setenv, tzset), which musl does not
// make safe against each other (getenv in its tzset reads the string setenv frees)
std::mutex& zone_mutex();

// Every line also to a syslog server over UDP (RFC 3164, facility user, tagged sendspin-link, from `host`): target
// "name-or-address[:port]" (514 by default), "" for none.  The name is looked up on a thread of its own; lines go
// there once it is found.  Lines written before are not sent
void set_remote(const std::string& target, const std::string& host);

// A real-time thread (the audio output and capture) must not wait on the log file: on one marked so, a line is only
// formatted into a small fixed buffer (no I/O, no allocation here, no waiting for a lock: a line that would wait is
// counted as dropped), stamped with its time, and written later by the next ordinary line from another thread or by
// flush_deferred (the main loop calls it).  A full buffer drops lines and says how many.  (Arguments the caller
// builds, sl::log::err(), still allocate: the rare error lines only)
void defer_this_thread();
void flush_deferred();

// errno's text, thread-safe (strerror is not)
std::string err(int e);
std::string err();             // errno's

}  // namespace sl::log

#define LOGE(tag, ...) ::sl::log::write(::sl::log::ERROR, tag, __VA_ARGS__)
#define LOGW(tag, ...) ::sl::log::write(::sl::log::WARN, tag, __VA_ARGS__)
#define LOGI(tag, ...) ::sl::log::write(::sl::log::INFO, tag, __VA_ARGS__)
#define LOGD(tag, ...) do { if (::sl::log::enabled(::sl::log::DEBUG)) ::sl::log::write(::sl::log::DEBUG, tag, __VA_ARGS__); } while (0)
