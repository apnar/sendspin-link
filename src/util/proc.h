// sendspin-link: running the system's commands (link-net, link-bt, wpa_cli, iw).  Never through a shell: the
// arguments go to execv as they are.  A child runs in a session of its own with none of our descriptors but stdio
// (a child left running, link-net's trial, must not hold our sockets past a restart)
#pragma once

#include <string>
#include <vector>

namespace sl::proc {

// wait: the exit status (-1: it could not run, or died of a signal); else at once (a double fork, init reaps it), 0
int run(const std::vector<std::string>& args, bool wait = true);

// Its standard output (at most `max` bytes and `secs` seconds; then it and its session are killed); stderr dropped
std::string capture(const std::vector<std::string>& args, int secs, size_t max = 65536);

// The last non-empty line of a text, without its line end
std::string last_line(const std::string& text);

}  // namespace sl::proc
