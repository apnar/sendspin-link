// sendspin-link: running the system's commands (link-net, link-bt, wpa_cli, iw).  Never through a shell: the
// arguments go to execv as they are.  A child runs in a session of its own with none of our descriptors but stdio
// (a child left running, link-net's trial, must not hold our sockets past a restart)
#pragma once

#include <atomic>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace sl::proc {

// Commands a thread runs on behalf of something that can be abandoned (a page's Wi-Fi scan, an update check): while
// a thread has a Cancel set (Cancel::Scope), the commands it runs and waits for are noted, and cancel() kills them
// and their sessions and makes the thread's next ones return at once (run: -1, capture: "").  For the player's stop,
// which must not wait out a 90 s scan.  reset() makes it usable again
class Cancel {
public:
    void cancel();
    void reset() { cancelled_.store(false); }
    bool cancelled() const { return cancelled_.load(); }
    // the calling thread's commands belong to c while the scope lives
    struct Scope {
        explicit Scope(Cancel* c);
        ~Scope();
        Scope(const Scope&) = delete;
        Scope& operator=(const Scope&) = delete;
    };
    // within a Scope: commands that must not be cut half way (link-net apply, confirm, revert: short, and they change
    // the network's state) run as if no Cancel were set, also after a cancel
    struct Shield {
        Shield();
        ~Shield();
        Shield(const Shield&) = delete;
        Shield& operator=(const Shield&) = delete;

    private:
        Cancel* saved_;
    };
    bool add(int pid);       // (proc.cpp) false: already cancelled, the child is killed at once
    void remove(int pid);

private:
    std::atomic<bool> cancelled_{false};
    std::mutex mu_;
    std::set<int> pids_;
};

// wait: the exit status (-1: it could not run, or died of a signal); else at once (a double fork, init reaps it), 0
int run(const std::vector<std::string>& args, bool wait = true);

// Its standard output (at most `max` bytes and `secs` seconds; then it and its session are killed); stderr dropped
std::string capture(const std::vector<std::string>& args, int secs, size_t max = 65536);

// The last non-empty line of a text, without its line end
std::string last_line(const std::string& text);

}  // namespace sl::proc
