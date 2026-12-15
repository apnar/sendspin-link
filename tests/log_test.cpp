// The log's deferred lines (src/util/log.cpp): a thread marked as real-time only buffers its lines, which come out
// in order, with their own time, at the next flush or the next ordinary line; a full buffer drops the rest and says
// how many
#include <fcntl.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>

#include "util/fs.h"
#include "util/log.h"

static int fails = 0;
static void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++fails;
}

int main() {
    char path[] = "/tmp/sl-log-test-XXXXXX";
    const int fd = mkstemp(path);
    if (fd < 0) return 2;
    const int saved = dup(2);
    dup2(fd, 2);   // the log writes to stderr
    auto text = [&] {
        std::string s;
        sl::fs::read_all(path, &s, 1 << 20);
        return s;
    };

    std::thread([] {
        sl::log::defer_this_thread();
        LOGW("output", "underrun %u", 1u);
        LOGW("output", "underrun %u", 2u);
    }).join();
    check(text().empty(), "a real-time thread's lines are not written by it");
    sl::log::flush_deferred();
    std::string t = text();
    check(t.find("W output: underrun 1\n") != std::string::npos && t.find("underrun 2") > t.find("underrun 1"),
          "flushed, in order");

    std::thread([] {
        sl::log::defer_this_thread();
        LOGW("capture", "overrun %u", 7u);
    }).join();
    LOGI("main", "an ordinary line");
    t = text();
    check(t.find("overrun 7") != std::string::npos && t.find("overrun 7") < t.find("an ordinary line"),
          "an ordinary line writes the deferred ones first");

    std::thread([] {
        sl::log::defer_this_thread();
        auto* tag = new std::string("capture-reopen");   // (a tag that is gone before the flush: KernelPcm's)
        LOGW(tag->c_str(), "open failed");
        delete tag;
    }).join();
    sl::log::flush_deferred();
    check(text().find("W capture-reopen: open failed") != std::string::npos, "a tag freed before the flush: copied");

    std::thread([] {
        sl::log::defer_this_thread();
        for (unsigned i = 0; i < 40; i++) LOGW("output", "burst %u", i);
    }).join();
    sl::log::flush_deferred();
    t = text();
    check(t.find("burst 31\n") != std::string::npos && t.find("burst 32\n") == std::string::npos &&
              t.find("8 lines of the audio threads dropped") != std::string::npos,
          "a full buffer: 32 kept, the 8 dropped counted");

    dup2(saved, 2);
    close(fd);
    unlink(path);
    std::printf("%s\n", fails ? "FAILED" : "all passed");
    return fails ? 1 : 0;
}
