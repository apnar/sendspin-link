// The SBC decoder (src/sbc_decoder.cpp) against BlueZ's: tests/data/sbc holds streams made by BlueZ's sbcenc in
// several modes, each with what BlueZ's sbcdec makes of it (stereo s16le, mono copied to both sides).  Ours is
// floating point, BlueZ's fixed point: they must agree to within a few LSB (better than 65 dB).  Then a bad CRC, a
// short buffer and garbage
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "sbc_decoder.h"

#ifndef SL_TEST_DATA
#define SL_TEST_DATA "tests/data"
#endif

static int fails = 0;
static void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) ++fails;
}

static std::vector<uint8_t> load(const std::string& path) {
    std::vector<uint8_t> d;
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return d;
    int c;
    while ((c = std::fgetc(f)) != EOF) d.push_back(static_cast<uint8_t>(c));
    std::fclose(f);
    return d;
}

int main() {
    const char* vectors[][2] = {{"joint_44k_8sb_bp53", "44100"}, {"stereo_48k_4sb_bp32", "48000"},
                                {"mono_48k_8sb_snr", "48000"}, {"dual_32k_8sb_b12", "32000"},
                                {"joint_16k_4sb_b4", "16000"}};
    for (const auto& v : vectors) {
        const std::string base = std::string(SL_TEST_DATA) + "/sbc/" + v[0];
        const std::vector<uint8_t> sbc = load(base + ".sbc"), ref = load(base + ".pcm");
        check(!sbc.empty() && !ref.empty(), std::string(v[0]) + ": the files are there");
        if (sbc.empty() || ref.empty()) continue;
        SbcDecoder dec;
        std::vector<int16_t> out;
        int16_t pcm[SbcDecoder::MAX_FRAMES * 2];
        SbcDecoder::Frame f;
        size_t at = 0;
        bool bad = false;
        uint32_t rate = 0;
        while (at < sbc.size()) {
            const long r = dec.decode(sbc.data() + at, sbc.size() - at, pcm, &f);
            if (r <= 0) { bad = r < 0; break; }
            out.insert(out.end(), pcm, pcm + 2 * f.frames);
            at += static_cast<size_t>(r);
            rate = f.rate;
        }
        check(!bad && at == sbc.size(), std::string(v[0]) + ": every frame decoded");
        check(rate == static_cast<uint32_t>(std::atoi(v[1])), std::string(v[0]) + ": the rate");
        const size_t n = std::min(out.size(), ref.size() / 2);
        check(n == ref.size() / 2, std::string(v[0]) + ": as many samples as BlueZ's");
        double sig = 0, err = 0;
        int maxd = 0;
        for (size_t i = 0; i < n; i++) {
            int16_t r;
            std::memcpy(&r, ref.data() + 2 * i, 2);
            sig += static_cast<double>(r) * r;
            const int d = out[i] - r;
            err += static_cast<double>(d) * d;
            maxd = std::max(maxd, std::abs(d));
        }
        const double snr = 10 * std::log10(sig / std::max(err, 1e-9));
        char msg[160];
        std::snprintf(msg, sizeof msg, "%s: agrees with BlueZ (%.1f dB, at most %d LSB apart)", v[0], snr, maxd);
        check(snr > 65 && maxd <= 16, msg);
    }

    // a frame whose CRC is wrong: -1, its length to skip, silence out; one cut short: 0
    std::vector<uint8_t> sbc = load(std::string(SL_TEST_DATA) + "/sbc/joint_44k_8sb_bp53.sbc");
    if (sbc.size() > 200) {
        SbcDecoder dec;
        int16_t pcm[SbcDecoder::MAX_FRAMES * 2];
        SbcDecoder::Frame f;
        const size_t len = SbcDecoder::frame_length(sbc.data(), sbc.size());
        check(len > 4 && len < 200, "a frame's length from its header");
        std::vector<uint8_t> bad(sbc.begin(), sbc.begin() + static_cast<long>(len));
        bad[3] ^= 0x5a;
        check(dec.decode(bad.data(), bad.size(), pcm, &f) == -1 && f.length == len, "a wrong CRC: -1 and the length");
        check(dec.decode(sbc.data(), len - 1, pcm, &f) == 0, "a frame cut short: 0");
        const uint8_t junk[] = {0x9c, 0xff, 0xff, 0x00, 1, 2, 3};
        check(dec.decode(junk, sizeof junk, pcm, &f) == 0, "a bitpool beyond the mode's: not a frame");
        const uint8_t nosync[] = {0x9d, 0x31, 0x20, 0x00, 1, 2, 3, 4, 5, 6, 7, 8};
        check(dec.decode(nosync, sizeof nosync, pcm, &f) == 0, "no sync word: not a frame");
    }
    // garbage of every kind decodes or is refused, never read past
    {
        SbcDecoder dec;
        int16_t pcm[SbcDecoder::MAX_FRAMES * 2];
        SbcDecoder::Frame f;
        uint32_t x = 12345;
        for (int t = 0; t < 20000; t++) {
            uint8_t b[600];
            const size_t n = 4 + (x % 500);
            for (size_t i = 0; i < n; i++) {
                x = x * 1103515245 + 12345;
                b[i] = static_cast<uint8_t>(x >> 16);
            }
            b[0] = 0x9c;
            std::vector<uint8_t> exact(b, b + n);   // (exactly n bytes: ASan sees any read beyond)
            dec.decode(exact.data(), exact.size(), pcm, &f);
        }
        check(true, "random frames: no read out of bounds");
    }
    std::printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails ? 1 : 0;
}
