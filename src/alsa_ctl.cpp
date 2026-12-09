// sendspin-link: ALSA mixer controls by name (alsa_ctl.h)
#include "alsa_ctl.h"

#include <fcntl.h>
#include <sound/asound.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstring>

namespace {

bool info_of(int fd, const char* name, snd_ctl_elem_info* info) {
    std::memset(info, 0, sizeof *info);
    info->id.iface = SNDRV_CTL_ELEM_IFACE_MIXER;
    std::snprintf(reinterpret_cast<char*>(info->id.name), sizeof info->id.name, "%s", name);
    if (ioctl(fd, SNDRV_CTL_IOCTL_ELEM_INFO, info)) {
        std::fprintf(stderr, "mixer: no control '%s': %s\n", name, std::strerror(errno));
        return false;
    }
    return true;
}

}  // namespace

AlsaCtl::~AlsaCtl() {
    if (fd_ >= 0) ::close(fd_);
}

bool AlsaCtl::open() {
    if (fd_ >= 0) return true;
    char path[48];
    std::snprintf(path, sizeof path, "/dev/snd/controlC%d", card_);
    fd_ = ::open(path, O_RDWR | O_CLOEXEC);
    if (fd_ < 0) std::fprintf(stderr, "mixer: %s: %s\n", path, std::strerror(errno));
    return fd_ >= 0;
}

bool AlsaCtl::set_int(const char* name, std::initializer_list<long> values) {
    snd_ctl_elem_info info;
    if (!open() || !info_of(fd_, name, &info)) return false;
    if (info.type != SNDRV_CTL_ELEM_TYPE_INTEGER && info.type != SNDRV_CTL_ELEM_TYPE_BOOLEAN) {
        std::fprintf(stderr, "mixer: '%s' is not an integer control\n", name);
        return false;
    }
    snd_ctl_elem_value v;
    std::memset(&v, 0, sizeof v);
    v.id = info.id;
    unsigned n = 0;
    long last = 0;
    for (long x : values) {
        if (n < info.count) v.value.integer.value[n++] = x;
        last = x;
    }
    for (; n < info.count; n++) v.value.integer.value[n] = last;   // one value: every channel
    if (ioctl(fd_, SNDRV_CTL_IOCTL_ELEM_WRITE, &v)) {
        std::fprintf(stderr, "mixer: '%s': %s\n", name, std::strerror(errno));
        return false;
    }
    return true;
}

bool AlsaCtl::set_enum(const char* name, const char* item) {
    snd_ctl_elem_info info;
    if (!open() || !info_of(fd_, name, &info)) return false;
    if (info.type != SNDRV_CTL_ELEM_TYPE_ENUMERATED) {
        std::fprintf(stderr, "mixer: '%s' is not an enumerated control\n", name);
        return false;
    }
    unsigned items = info.value.enumerated.items;
    for (unsigned i = 0; i < items; i++) {
        info.value.enumerated.item = i;
        if (ioctl(fd_, SNDRV_CTL_IOCTL_ELEM_INFO, &info)) break;
        if (std::strcmp(info.value.enumerated.name, item) != 0) continue;
        snd_ctl_elem_value v;
        std::memset(&v, 0, sizeof v);
        v.id = info.id;
        for (unsigned c = 0; c < info.count; c++) v.value.enumerated.item[c] = i;
        if (ioctl(fd_, SNDRV_CTL_IOCTL_ELEM_WRITE, &v)) {
            std::fprintf(stderr, "mixer: '%s' = '%s': %s\n", name, item, std::strerror(errno));
            return false;
        }
        return true;
    }
    std::fprintf(stderr, "mixer: '%s' has no item '%s'\n", name, item);
    return false;
}

bool AlsaCtl::get_int(const char* name, long* value) {
    snd_ctl_elem_info info;
    if (!open() || !info_of(fd_, name, &info)) return false;
    snd_ctl_elem_value v;
    std::memset(&v, 0, sizeof v);
    v.id = info.id;
    if (ioctl(fd_, SNDRV_CTL_IOCTL_ELEM_READ, &v)) return false;
    *value = info.type == SNDRV_CTL_ELEM_TYPE_ENUMERATED ? static_cast<long>(v.value.enumerated.item[0])
                                                         : v.value.integer.value[0];
    return true;
}
