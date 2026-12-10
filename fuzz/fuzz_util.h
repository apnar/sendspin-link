// sendspin-link fuzz harnesses: one connection over a socketpair.  The harness's thread serves; a helper thread
// writes the input, shuts its side for writing and reads everything back until the server closes.
#pragma once

#include <sys/socket.h>
#include <unistd.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <thread>

inline void over_socketpair(const uint8_t* data, size_t size, const std::function<void(int)>& serve, bool server_closes) {
    int sv[2];
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv)) return;
    std::thread peer([&] {
        size_t off = 0;
        while (off < size) {
            ssize_t w = ::send(sv[1], data + off, size - off, MSG_NOSIGNAL);
            if (w <= 0) break;
            off += static_cast<size_t>(w);
        }
        ::shutdown(sv[1], SHUT_WR);
        char buf[4096];
        while (::recv(sv[1], buf, sizeof buf, 0) > 0) {}
        ::close(sv[1]);
    });
    serve(sv[0]);
    if (!server_closes) ::close(sv[0]);
    peer.join();
}
