// sendspin-link: small files (fs.h)
#include "util/fs.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <algorithm>
#include <cstdlib>

namespace sl::fs {

namespace {
// up to max bytes from the start of a file
bool read_head(const std::string& path, std::string* out, size_t max) {
    int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    out->clear();
    char buf[4096];
    while (out->size() < max) {
        ssize_t n = ::read(fd, buf, std::min(sizeof buf, max - out->size()));
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        out->append(buf, static_cast<size_t>(n));
    }
    ::close(fd);
    return true;
}
}  // namespace

std::string read_word(const std::string& path) {
    std::string s;
    if (!read_head(path, &s, 256)) return "";
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_first_of(" \t\r\n", a);
    return s.substr(a, b == std::string::npos ? std::string::npos : b - a);
}

long read_long(const std::string& path, long dflt) {
    std::string w = read_word(path);
    if (w.empty()) return dflt;
    char* end = nullptr;
    errno = 0;
    long v = std::strtol(w.c_str(), &end, 10);
    return end == w.c_str() || errno ? dflt : v;
}

double read_double(const std::string& path, double dflt) {
    std::string w = read_word(path);
    if (w.empty()) return dflt;
    char* end = nullptr;
    double v = std::strtod(w.c_str(), &end);
    return end == w.c_str() ? dflt : v;
}

bool read_all(const std::string& path, std::string* out, size_t max) { return read_head(path, out, max); }

std::string read_tail(const std::string& path, size_t max) {
    int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return "";
    struct stat st{};
    std::string out;
    if (::fstat(fd, &st) == 0) {
        off_t size = st.st_size, from = size > static_cast<off_t>(max) ? size - static_cast<off_t>(max) : 0;
        out.resize(static_cast<size_t>(size - from));
        ssize_t n = ::pread(fd, out.data(), out.size(), from);
        out.resize(n > 0 ? static_cast<size_t>(n) : 0);
        if (from)
            if (size_t nl = out.find('\n'); nl != std::string::npos) out.erase(0, nl + 1);
    }
    ::close(fd);
    return out;
}

bool write_atomic(const std::string& path, const std::string& data, unsigned mode) {
    std::string tmp = path + ".tmp";
    int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, mode);
    if (fd < 0) return false;
    bool ok = ::write(fd, data.data(), data.size()) == static_cast<ssize_t>(data.size()) && ::fsync(fd) == 0;
    ::close(fd);
    if (ok) ok = ::rename(tmp.c_str(), path.c_str()) == 0;
    if (!ok) ::unlink(tmp.c_str());
    return ok;
}

bool exists(const std::string& path) { return ::access(path.c_str(), F_OK) == 0; }

}  // namespace sl::fs
