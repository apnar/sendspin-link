// sendspin-link: ALSA mixer controls by name, on the kernel's control interface (/dev/snd/controlC<card>).
//
// The kernel looks a control up by interface and name when numid is 0, so no element list is walked.  Used for
// the Echo Link's routing (the settings Amazon's audio HAL leaves behind once it has played), the input choice
// (CS8422) and the hardware volume (CS42526).
#pragma once

#include <cstdint>
#include <initializer_list>

class AlsaCtl {
public:
    explicit AlsaCtl(int card = 0) : card_(card) {}
    ~AlsaCtl();
    AlsaCtl(const AlsaCtl&) = delete;
    AlsaCtl& operator=(const AlsaCtl&) = delete;

    bool open();
    // An integer or boolean control: one value for every channel, or one per channel
    bool set_int(const char* name, std::initializer_list<long> values);
    bool set_bool(const char* name, bool on) { return set_int(name, {on ? 1L : 0L}); }
    // An enumerated control by its item's name
    bool set_enum(const char* name, const char* item);
    bool get_int(const char* name, long* value);

private:
    int card_;
    int fd_ = -1;
};
