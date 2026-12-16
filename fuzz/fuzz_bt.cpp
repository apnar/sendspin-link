// Bluetooth audio's protocols as anything in Bluetooth range may send them (SDP needs no pairing; AVDTP and AVRCP
// come from paired phones, but a phone is not to be trusted with the Link's memory either): the first byte picks
// the target, the rest is a run of packets, each a length and its bytes (one byte below 0x80; with its top bit set,
// its low 7 bits and the next byte), through one SDP server, one AVDTP sink and one AVRCP target in turn (their
// state carried from packet to packet), and every packet as a media packet whose SBC frames are decoded
#include <cstddef>
#include <cstdint>
#include <string>

#include "avdtp.h"
#include "avrcp.h"
#include "bt_sdp.h"
#include "sbc_decoder.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    static const sdp::Server sdp(sdp::audio_records());
    if (size < 1) return 0;
    const uint8_t which = data[0];
    AvdtpSink av;
    Avrcp rc;
    SbcDecoder dec;
    size_t i = 1;
    while (i < size) {
        size_t n = data[i++];
        if ((n & 0x80) && i < size) n = (n & 0x7f) << 8 | data[i++];
        if (n > size - i) n = size - i;
        const uint8_t* p = data + i;
        switch (which % 4) {
            case 0: {
                const uint16_t mtu = static_cast<uint16_t>(48 + (which >> 2) * 37);
                const std::string r = sdp.handle(p, n, mtu);
                if (r.size() > mtu || r.size() < 5) __builtin_trap();   // within the MTU, a whole PDU header
                break;
            }
            case 1: {
                AvdtpSink::Event ev;
                av.handle(p, n, &ev);
                av.delay_report(1700);
                (void)av.describe();
                break;
            }
            case 2: {
                int vol;
                int step;
                rc.handle(p, n, &vol, &step);
                if (vol > 127) __builtin_trap();
                rc.volume_changed(static_cast<uint8_t>(n));
                break;
            }
            default: {
                const uint8_t* fr;
                size_t len;
                uint16_t seq;
                if (AvdtpSink::media_payload(p, n, &fr, &len, &seq)) {
                    if (fr < p || fr + len > p + n) __builtin_trap();
                    int16_t pcm[SbcDecoder::MAX_FRAMES * 2];
                    while (len) {
                        SbcDecoder::Frame f;
                        const long r = dec.decode(fr, len, pcm, &f);
                        if (r == 0) break;
                        const size_t used = r > 0 ? static_cast<size_t>(r) : f.length;
                        if (used == 0 || used > len || f.frames > SbcDecoder::MAX_FRAMES) __builtin_trap();
                        fr += used;
                        len -= used;
                    }
                }
            }
        }
        i += n;
    }
    return 0;
}
