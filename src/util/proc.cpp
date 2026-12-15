// sendspin-link: running commands (proc.h)
#include "util/proc.h"

#include <fcntl.h>
#include <poll.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <csignal>

#include "util/clock.h"

namespace sl::proc {

namespace {

// The argument vector, made before the fork: the child of a process with threads may only make async-signal-safe
// calls (another thread may have held the allocator's lock at the fork), so it allocates nothing
std::vector<char*> argv_of(const std::vector<std::string>& args) {
    std::vector<char*> av;
    av.reserve(args.size() + 1);
    for (const auto& a : args) av.push_back(const_cast<char*>(a.c_str()));
    av.push_back(nullptr);
    return av;
}

// In the child: its own session, stdio only, the default SIGPIPE, then the program (exits 127 when it cannot run).
// Async-signal-safe calls only
[[noreturn]] void exec_child(char* const* av) {
    setsid();
    for (int fd = 3; fd < 1024; fd++) close(fd);
    struct sigaction sa {};
    sa.sa_handler = SIG_DFL;
    sigaction(SIGPIPE, &sa, nullptr);
    execv(av[0], av);
    _exit(127);
}

int wait_status(pid_t pid) {
    int st = 0;
    while (waitpid(pid, &st, 0) < 0)
        if (errno != EINTR) return -1;
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

thread_local Cancel* t_cancel = nullptr;

// a forked child noted in the thread's Cancel (if any); false: cancelled, killed already
bool note(pid_t pid) { return t_cancel == nullptr || t_cancel->add(pid); }
void unnote(pid_t pid) {
    if (t_cancel) t_cancel->remove(pid);
}

}  // namespace

Cancel::Scope::Scope(Cancel* c) { t_cancel = c; }
Cancel::Scope::~Scope() { t_cancel = nullptr; }
Cancel::Shield::Shield() : saved_(t_cancel) { t_cancel = nullptr; }
Cancel::Shield::~Shield() { t_cancel = saved_; }

void Cancel::cancel() {
    std::lock_guard<std::mutex> l(mu_);
    cancelled_.store(true);
    // the child leads a session of its own once it has called setsid: it and what it started.  Just after the fork
    // it may not have yet: the child itself too
    for (int pid : pids_) {
        kill(-pid, SIGKILL);
        kill(pid, SIGKILL);
    }
}

bool Cancel::add(int pid) {
    std::lock_guard<std::mutex> l(mu_);
    if (cancelled_.load()) {
        kill(-pid, SIGKILL);
        kill(pid, SIGKILL);
        return false;
    }
    pids_.insert(pid);
    return true;
}

void Cancel::remove(int pid) {
    std::lock_guard<std::mutex> l(mu_);
    pids_.erase(pid);
}

int run(const std::vector<std::string>& args, bool wait) {
    if (args.empty()) return -1;
    if (wait && t_cancel && t_cancel->cancelled()) return -1;
    std::vector<char*> av = argv_of(args);
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        if (!wait && fork() != 0) _exit(0);
        exec_child(av.data());
    }
    if (wait) note(pid);
    int st = wait_status(pid);
    if (wait) unnote(pid);
    return wait ? st : 0;
}

std::string capture(const std::vector<std::string>& args, int secs, size_t max) {
    if (args.empty()) return "";
    if (t_cancel && t_cancel->cancelled()) return "";
    std::vector<char*> av = argv_of(args);
    int fd[2];
    if (pipe2(fd, O_CLOEXEC)) return "";
    pid_t pid = fork();
    if (pid < 0) {
        close(fd[0]);
        close(fd[1]);
        return "";
    }
    if (pid == 0) {
        dup2(fd[1], 1);
        int nul = open("/dev/null", O_RDWR);
        if (nul >= 0) dup2(nul, 2);
        exec_child(av.data());
    }
    close(fd[1]);
    note(pid);
    std::string out;
    const int64_t end = mono_ms() + secs * 1000LL;
    char buf[4096];
    bool eof = false;
    while (out.size() < max) {
        const int64_t left = end - mono_ms();
        if (left <= 0) break;
        pollfd p{fd[0], POLLIN, 0};
        int r = poll(&p, 1, static_cast<int>(left));
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        ssize_t n = read(fd[0], buf, sizeof buf);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) {
            eof = n == 0;
            break;
        }
        out.append(buf, static_cast<size_t>(n));
    }
    close(fd[0]);
    // past the time, over the size, or still running with its output closed: it and its session go (waiting for it
    // could outlast the time); after its end of output, it is waited for as it exits
    if (!eof) kill(-pid, SIGKILL);
    wait_status(pid);
    unnote(pid);
    if (out.size() > max) out.resize(max);
    return out;
}

std::string last_line(const std::string& text) {
    size_t e = text.find_last_not_of("\r\n ");
    if (e == std::string::npos) return "";
    size_t b = text.rfind('\n', e);
    return text.substr(b == std::string::npos ? 0 : b + 1, e + 1 - (b == std::string::npos ? 0 : b + 1));
}

}  // namespace sl::proc
