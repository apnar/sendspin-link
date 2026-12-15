// SBC decoder: see sbc_decoder.h.  Section numbers are the A2DP specification's (v1.3), Appendix B
#include "sbc_decoder.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

// B.12.8: the prototype filters' coefficients (the analysis window; the synthesis window is the same times -M,
// B.12.6.4)
constexpr float PROTO_4_40[40] = {
    0.00000000E+00f,  5.36548976E-04f,  1.49188357E-03f,  2.73370904E-03f,  3.83720193E-03f,
    3.89205149E-03f,  1.86581691E-03f,  -3.06012286E-03f, -1.09137620E-02f, -2.04385087E-02f,
    -2.88757392E-02f, -3.21939290E-02f, -2.58767811E-02f, -6.13245186E-03f, 2.88217274E-02f,
    7.76463494E-02f,  1.35593274E-01f,  1.94987841E-01f,  2.46636662E-01f,  2.81828203E-01f,
    2.94315332E-01f,  2.81828203E-01f,  2.46636662E-01f,  1.94987841E-01f,  1.35593274E-01f,
    7.76463494E-02f,  2.88217274E-02f,  -6.13245186E-03f, -2.58767811E-02f, -3.21939290E-02f,
    -2.88757392E-02f, -2.04385087E-02f, -1.09137620E-02f, -3.06012286E-03f, 1.86581691E-03f,
    3.89205149E-03f,  3.83720193E-03f,  2.73370904E-03f,  1.49188357E-03f,  5.36548976E-04f,
};
constexpr float PROTO_8_80[80] = {
    0.00000000E+00f,  1.56575398E-04f,  3.43256425E-04f,  5.54620202E-04f,  8.23919506E-04f,
    1.13992507E-03f,  1.47640169E-03f,  1.78371725E-03f,  2.01182542E-03f,  2.10371989E-03f,
    1.99454554E-03f,  1.61656283E-03f,  9.02154502E-04f,  -1.78805361E-04f, -1.64973098E-03f,
    -3.49717454E-03f, -5.65949473E-03f, -8.02941163E-03f, -1.04584443E-02f, -1.27472335E-02f,
    -1.46525263E-02f, -1.59045603E-02f, -1.62208471E-02f, -1.53184106E-02f, -1.29371806E-02f,
    -8.85757540E-03f, -2.92408442E-03f, 4.91578024E-03f,  1.46404076E-02f,  2.61098752E-02f,
    3.90751381E-02f,  5.31873032E-02f,  6.79989431E-02f,  8.29847578E-02f,  9.75753918E-02f,
    1.11196689E-01f,  1.23264548E-01f,  1.33264415E-01f,  1.40753505E-01f,  1.45389847E-01f,
    1.46955068E-01f,  1.45389847E-01f,  1.40753505E-01f,  1.33264415E-01f,  1.23264548E-01f,
    1.11196689E-01f,  9.75753918E-02f,  8.29847578E-02f,  6.79989431E-02f,  5.31873032E-02f,
    3.90751381E-02f,  2.61098752E-02f,  1.46404076E-02f,  4.91578024E-03f,  -2.92408442E-03f,
    -8.85757540E-03f, -1.29371806E-02f, -1.53184106E-02f, -1.62208471E-02f, -1.59045603E-02f,
    -1.46525263E-02f, -1.27472335E-02f, -1.04584443E-02f, -8.02941163E-03f, -5.65949473E-03f,
    -3.49717454E-03f, -1.64973098E-03f, -1.78805361E-04f, 9.02154502E-04f,  1.61656283E-03f,
    1.99454554E-03f,  2.01182542E-03f,  2.10371989E-03f,  1.78371725E-03f,  1.47640169E-03f,
    1.13992507E-03f,  8.23919506E-04f,  5.54620202E-04f,  3.43256425E-04f,  1.56575398E-04f,
};

// B.12.6.3: the offsets for loudness allocation, by sampling frequency (16, 32, 44.1, 48 kHz)
constexpr int OFFSET4[4][4] = {{-1, 0, 0, 0}, {-2, 0, 0, 1}, {-2, 0, 0, 1}, {-2, 0, 0, 1}};
constexpr int OFFSET8[4][8] = {{-2, 0, 0, 0, 0, 0, 0, 1}, {-3, 0, 0, 0, 0, 0, 1, 2},
                               {-4, 0, 0, 0, 0, 0, 1, 2}, {-4, 0, 0, 0, 0, 0, 1, 2}};
constexpr uint32_t RATES[4] = {16000, 32000, 44100, 48000};
enum { MONO = 0, DUAL = 1, STEREO = 2, JOINT = 3 };

struct Bits {
    const uint8_t* p;
    size_t bit = 0;
    uint32_t get(int n) {
        uint32_t v = 0;
        for (int i = 0; i < n; i++, bit++) v = v << 1 | ((p[bit >> 3] >> (7 - (bit & 7))) & 1);
        return v;
    }
};

// The synthesis matrix N[k][i] = cos((i + 0.5)(k + M/2) pi / M), for M = 4 and 8 (B.12.6.4)
struct Matrix {
    float n4[8][4];
    float n8[16][8];
    Matrix() {
        for (int k = 0; k < 8; k++)
            for (int i = 0; i < 4; i++) n4[k][i] = static_cast<float>(std::cos((i + 0.5) * (k + 2) * M_PI / 4));
        for (int k = 0; k < 16; k++)
            for (int i = 0; i < 8; i++) n8[k][i] = static_cast<float>(std::cos((i + 0.5) * (k + 4) * M_PI / 8));
    }
};
const Matrix& matrix() {
    static const Matrix m;
    return m;
}

// B.12.6.3: bits per subband from the bitneeds, for one channel (mono, dual channel) or both (stereo, joint stereo)
void allocate(const int sf[2][8], int channels_joint, int subbands, int bitpool, int alloc_snr, int fs,
              int bits[2][8]) {
    const int(*off) = subbands == 4 ? OFFSET4[fs] : OFFSET8[fs];
    int need[2][8];
    for (int ch = 0; ch < 2; ch++)
        for (int sb = 0; sb < subbands; sb++) {
            if (alloc_snr) {
                need[ch][sb] = sf[ch][sb];
            } else if (sf[ch][sb] == 0) {
                need[ch][sb] = -5;
            } else {
                int loud = sf[ch][sb] - off[sb];
                need[ch][sb] = loud > 0 ? loud / 2 : loud;
            }
        }
    // channels_joint: 1 one channel alone (ch 0), 2 both together
    auto run = [&](int ch_first, int nch) {
        int maxneed = 0;
        for (int ch = ch_first; ch < ch_first + nch; ch++)
            for (int sb = 0; sb < subbands; sb++) maxneed = std::max(maxneed, need[ch][sb]);
        int bitcount = 0, slicecount = 0, bitslice = maxneed + 1;
        do {
            bitslice--;
            bitcount += slicecount;
            slicecount = 0;
            for (int ch = ch_first; ch < ch_first + nch; ch++)
                for (int sb = 0; sb < subbands; sb++) {
                    if (need[ch][sb] > bitslice + 1 && need[ch][sb] < bitslice + 16) slicecount++;
                    else if (need[ch][sb] == bitslice + 1) slicecount += 2;
                }
        } while (bitcount + slicecount < bitpool);
        if (bitcount + slicecount == bitpool) {
            bitcount += slicecount;
            bitslice--;
        }
        for (int ch = ch_first; ch < ch_first + nch; ch++)
            for (int sb = 0; sb < subbands; sb++)
                bits[ch][sb] = need[ch][sb] < bitslice + 2 ? 0 : std::min(need[ch][sb] - bitslice, 16);
        // the rest of the pool, subband by subband (both channels' in turn)
        int ch = ch_first, sb = 0;
        auto step = [&] {
            if (nch == 2 && ch == ch_first) ch++;
            else { ch = ch_first; sb++; }
        };
        while (bitcount < bitpool && sb < subbands) {
            if (bits[ch][sb] >= 2 && bits[ch][sb] < 16) {
                bits[ch][sb]++;
                bitcount++;
            } else if (need[ch][sb] == bitslice + 1 && bitpool > bitcount + 1) {
                bits[ch][sb] = 2;
                bitcount += 2;
            }
            step();
        }
        ch = ch_first;
        sb = 0;
        while (bitcount < bitpool && sb < subbands) {
            if (bits[ch][sb] < 16) {
                bits[ch][sb]++;
                bitcount++;
            }
            step();
        }
    };
    if (channels_joint == 2) {
        run(0, 2);
    } else {
        run(0, 1);
        run(1, 1);   // (dual channel: the second channel on its own; mono: unused)
    }
}

}  // namespace

size_t SbcDecoder::frame_length(const uint8_t* p, size_t n) {
    if (n < 4 || p[0] != 0x9c) return 0;
    const int blocks = 4 * (((p[1] >> 4) & 3) + 1), mode = (p[1] >> 2) & 3, subbands = p[1] & 1 ? 8 : 4;
    const int ch = mode == MONO ? 1 : 2, bitpool = p[2];
    if (bitpool < 2 || bitpool > ((mode == MONO || mode == DUAL) ? 16 : 32) * subbands) return 0;
    size_t len = 4 + static_cast<size_t>(4 * subbands * ch) / 8;
    if (mode == MONO || mode == DUAL) len += (blocks * ch * bitpool + 7) / 8;
    else if (mode == STEREO) len += (blocks * bitpool + 7) / 8;
    else len += (subbands + blocks * bitpool + 7) / 8;
    return len;
}

void SbcDecoder::reset() { std::memset(v_, 0, sizeof v_); }

long SbcDecoder::decode(const uint8_t* p, size_t n, int16_t* out, Frame* f) {
    const size_t len = frame_length(p, n);
    if (!len || len > n) return 0;
    const int fs = p[1] >> 6, blocks = 4 * (((p[1] >> 4) & 3) + 1), mode = (p[1] >> 2) & 3;
    const int snr = (p[1] >> 1) & 1, subbands = p[1] & 1 ? 8 : 4, bitpool = p[2];
    const int ch = mode == MONO ? 1 : 2;
    f->rate = RATES[fs];
    f->channels = ch;
    f->frames = blocks * subbands;
    f->length = len;

    // the header's CRC: over bytes 1 and 2, the join bits and the scale factors (B.12.5)
    Bits b{p};
    b.bit = 32;
    int join[8] = {};
    if (mode == JOINT)
        for (int sb = 0; sb < subbands; sb++) join[sb] = static_cast<int>(b.get(1));
    int sf[2][8] = {};
    for (int c = 0; c < ch; c++)
        for (int sb = 0; sb < subbands; sb++) sf[c][sb] = static_cast<int>(b.get(4));
    {
        uint8_t crc = 0x0f;
        auto feed = [&crc](uint32_t bit) {
            const uint8_t top = crc >> 7;
            crc = static_cast<uint8_t>(crc << 1);
            if (top ^ bit) crc ^= 0x1d;
        };
        Bits h{p};
        h.bit = 8;
        for (int i = 0; i < 16; i++) feed(h.get(1));
        h.bit = 32;
        const size_t end = b.bit;
        while (h.bit < end) feed(h.get(1));
        if (crc != p[3]) {
            std::memset(out, 0, sizeof(int16_t) * 2 * static_cast<size_t>(f->frames));
            return -1;
        }
    }

    int bits[2][8] = {};
    allocate(sf, (mode == STEREO || mode == JOINT) ? 2 : 1, subbands, bitpool, snr, fs, bits);

    // the samples, then each subband's value (B.12.6.4: scale x ((2 s + 1) / levels - 1)), joint stereo undone
    float sbs[16][2][8];
    for (int blk = 0; blk < blocks; blk++) {
        for (int c = 0; c < ch; c++)
            for (int sb = 0; sb < subbands; sb++) {
                const int nb = bits[c][sb];
                if (!nb) { sbs[blk][c][sb] = 0; continue; }
                const auto s = static_cast<float>(b.get(nb));
                const auto levels = static_cast<float>((1u << nb) - 1);
                const float scale = std::ldexp(1.0f, sf[c][sb] + 1);
                sbs[blk][c][sb] = scale * ((s * 2.0f + 1.0f) / levels - 1.0f);
            }
        if (mode == JOINT)
            for (int sb = 0; sb < subbands; sb++)
                if (join[sb]) {
                    const float a = sbs[blk][0][sb], d = sbs[blk][1][sb];
                    sbs[blk][0][sb] = a + d;
                    sbs[blk][1][sb] = a - d;
                }
    }

    // the synthesis filter (B.12.6.4), each channel
    const Matrix& m = matrix();
    const int M = subbands;
    const float* proto = M == 4 ? PROTO_4_40 : PROTO_8_80;
    for (int c = 0; c < ch; c++) {
        float* v = v_[c];
        for (int blk = 0; blk < blocks; blk++) {
            std::memmove(v + 2 * M, v, sizeof(float) * 18 * static_cast<size_t>(M));
            for (int k = 0; k < 2 * M; k++) {
                float acc = 0;
                const float* row = M == 4 ? m.n4[k] : m.n8[k];
                for (int i = 0; i < M; i++) acc += row[i] * sbs[blk][c][i];
                v[k] = acc;
            }
            for (int j = 0; j < M; j++) {
                float x = 0;
                for (int i = 0; i < 5; i++) {
                    // U[i*2M + j] = V[i*4M + j], U[i*2M + M + j] = V[i*4M + 3M + j]; W = U x D; X[j] = sum W[j + M i'].
                    // D is the prototype times -M, its sign changing every 2M coefficients (D[n] for n in the i-th
                    // 2M-long stretch: (-1)^i)
                    const float sign = i & 1 ? -1.0f : 1.0f;
                    x += sign * v[i * 4 * M + j] * proto[i * 2 * M + j];
                    x += sign * v[i * 4 * M + 3 * M + j] * proto[i * 2 * M + M + j];
                }
                x *= -static_cast<float>(M);
                const long s = std::lround(x);
                const auto o = static_cast<int16_t>(std::clamp<long>(s, -32768, 32767));
                const size_t at = static_cast<size_t>(blk * M + j) * 2;
                out[at + static_cast<size_t>(c)] = o;
                if (ch == 1) out[at + 1] = o;
            }
        }
    }
    return static_cast<long>(len);
}
