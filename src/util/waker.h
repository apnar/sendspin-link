// sendspin-link: a thread's wake-up (an eventfd): it polls fd() beside its own descriptors with no timeout of its
// own, and wake() (a stop, or work for it) returns its poll at once.  Instead of waking every 250 ms to look at a flag
#pragma once

#include <sys/eventfd.h>
#include <unistd.h>

#include <cstdint>

namespace sl {

class Waker {
public:
    Waker() : fd_(eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK)) {}
    ~Waker() {
        if (fd_ >= 0) ::close(fd_);
    }
    Waker(const Waker&) = delete;
    Waker& operator=(const Waker&) = delete;

    int fd() const { return fd_; }
    // poll's timeout: none, or (no eventfd: poll ignores -1) a quarter second, so a stop is still seen
    int timeout_ms() const { return fd_ >= 0 ? -1 : 250; }
    void wake() const {
        uint64_t one = 1;
        (void)!::write(fd_, &one, sizeof one);
    }
    void drain() const {   // after a wake-up: ready for the next
        uint64_t v;
        (void)!::read(fd_, &v, sizeof v);
    }

private:
    int fd_;
};

}  // namespace sl
