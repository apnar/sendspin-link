// sendspin-link: the knob and the action button (link_controls.h)
#include "link_controls.h"

#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <cstring>
#include <string>

#include "util/clock.h"
#include "util/log.h"

int open_input_device(const char* want) {
    DIR* d = opendir("/dev/input");
    if (!d) return -1;
    int found = -1;
    while (dirent* e = readdir(d)) {   // NOLINT(concurrency-mt-unsafe): its own DIR
        if (std::strncmp(e->d_name, "event", 5) != 0) continue;
        std::string p = std::string("/dev/input/") + e->d_name;
        int fd = ::open(p.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
        if (fd < 0) continue;
        char name[64] = "";
        ioctl(fd, EVIOCGNAME(sizeof name - 1), name);
        if (std::strcmp(name, want) == 0) { found = fd; break; }
        ::close(fd);
    }
    closedir(d);
    if (found < 0) LOGI("controls", "no input device \"%s\"", want);
    return found;
}

LinkControls::~LinkControls() {
    run_.store(false);
    wake_.wake();
    if (thread_.joinable()) thread_.join();
    if (knob_fd_ >= 0) ::close(knob_fd_);
    if (keys_fd_ >= 0) ::close(keys_fd_);
}

bool LinkControls::start() {
    knob_fd_ = open_input_device("volumectrl@0");
    keys_fd_ = open_input_device("gpio-keys");
    if (knob_fd_ < 0 && keys_fd_ < 0) return false;
    run_.store(true);
    thread_ = std::thread([this] { run(); });
    return true;
}

int LinkControls::held_ms() const {
    // a hold that already fired the recovery is over: its lights (the green flashes) aren't drawn over again
    if (long_taken_.load()) return 0;
    int64_t at = down_at_ms_.load();
    return at ? static_cast<int>(sl::mono_ms() - at) : 0;
}

bool LinkControls::take_long_hold(int ms) {
    if (held_ms() < ms || long_taken_.load()) return false;
    long_taken_.store(true);
    return true;
}

void LinkControls::run() {
    pollfd fds[3] = {{knob_fd_, POLLIN, 0}, {keys_fd_, POLLIN, 0}, {wake_.fd(), POLLIN, 0}};
    while (run_.load()) {
        if (poll(fds, 3, wake_.timeout_ms()) <= 0) continue;
        for (int k = 0; k < 2; k++) {
            if (fds[k].fd < 0 || !(fds[k].revents & POLLIN)) continue;
            input_event ev[16];
            ssize_t n = ::read(fds[k].fd, ev, sizeof ev);
            for (ssize_t i = 0; n > 0 && i < n / static_cast<ssize_t>(sizeof ev[0]); i++) {
                const input_event& e = ev[i];
                if (e.type == EV_SYN) continue;
                LOGD("controls", "%s type %u code %u value %d",
                                           k ? "button" : "knob", e.type, e.code, e.value);
                // REL_X, one event per step of a smooth knob (no detents); the driver's +1 is counter-clockwise, and
                // clockwise is volume up
                if (k == 0 && e.type == EV_REL && (e.code == REL_X || e.code == REL_Y)) knob_ -= e.value;
                // the button: a press counts at release, if short; a hold goes to take_long_hold (the recovery)
                if (k == 1 && e.type == EV_KEY && e.value == 1) {
                    long_taken_.store(false);
                    down_at_ms_.store(sl::mono_ms());
                } else if (k == 1 && e.type == EV_KEY && e.value == 0) {
                    int64_t at = down_at_ms_.exchange(0);
                    if (at && !long_taken_.load() && sl::mono_ms() - at < 2000) presses_++;
                }
            }
        }
    }
}
