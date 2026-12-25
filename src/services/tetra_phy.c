/*
 * Copyright (C) 2026 Junqiang Shi, VA3BPF / BG8AM
 *
 * Redistribution and use in source and binary forms, with or without modification, are permitted provided that the
 * following conditions are met:
 *
 * 1. Redistributions of source code must retain the above copyright notice, this list of conditions and the following
 *    disclaimer.
 *
 * 2. Redistributions in binary form must reproduce the above copyright notice, this list of conditions and the
 *    following disclaimer in the documentation and/or other materials provided with the distribution.
 *
 * 3. Neither the name of the copyright holder nor the names of its contributors may be used to endorse or promote
 *    products derived from this software without specific prior written permission.
 *
 * 4. Use of this source code or binary releases for commercial purposes is strictly forbidden without the written
 *    permission of the copyright holder. This includes, without limitation, incorporation in a commercial product or
 *    incorporation into a product or project which allows commercial use.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDER AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES,
 * INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
 * SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY,
 * WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

/*
 * OpenDMR, service: TETRA downlink receive (tetra_phy.h, #669). From ETSI EN 300 392-2 V3.8.1; clause numbers are its.
 *
 * Demodulation. The discriminator's samples are the carrier's frequency, so their running sum is its phase: a
 * symbol's phase change (pi/4-DQPSK, clause 5: +-pi/4, +-3pi/4) is the sum's difference across the symbol. The sum is
 * kept for each sample; read between samples linearly. Times are in 1/15 of a sample: at 38.4 kHz a symbol (18 kHz)
 * is 32/15 samples, so a symbol is 32 of them and a burst (255 symbols) 8160, 544 samples, exactly. The radio's audio
 * path cuts the discriminator's highs (#669: -6 dB at 8 kHz): an equaliser on the phase changes taken one sample
 * apart (TETRA_EQ of them and a constant: the frequency's offset), fitted by least squares on the synchronization
 * bursts' known symbols and sure decisions (each burst's weight 0.9 of the next's). The radio's CPU has no FPU: all
 * but the equaliser's solving (once a second) in integers.
 *
 * The time line. Hunting: every other sample, the synchronization training sequence (y, 19 symbols, 9.4.4.3.4) by
 * correlation (its mean taken out: the frequency offset; either sign: the discriminator's polarity), COARSE_R2; then
 * HUNT_R2 on it or a sample either side; the best within a sample by all the burst's 70 known symbols (at least
 * FOUND_R2): locked. Its BSCH decoded gives the timeslot and frame; when it does not (weak signals: one in five at
 * 6 dB), the time line is kept and the BSCH tried again where the next synchronization bursts can be (71 bursts on,
 * a timeslot earlier each multiframe, 75 once in four) for TRY_MULTIFRAMES. Locked: a burst every 8160; each one's
 * kind by its known symbols (y: synchronization burst, n or p: normal, 9.4.4.2.5 / 9.4.4.2.6), a synchronization
 * burst by its place once the TDMA is known (frame 18, timeslot 4 - (MN + 1) mod 4, 9.5.2: decoded however weak), its
 * timing moved toward the best correlation within +-TRACK of where it was due; MAX_MISSES bursts in a row without
 * one: lost.
 *
 * Decoding (clause 8): the BSCH (60 bits, SYNC PDU 21.4.4.2 and D-MLE-SYNC 18.4.2.1) of each synchronization burst;
 * SCH/HD blocks (124 bits) in its block 2 and in both halves of a normal burst with training sequence 2: SYSINFO
 * (21.4.4.1 and D-MLE-SYSINFO 18.4.2.2) taken, others counted. Each: descrambled (8.2.5), deinterleaved (8.2.4.1),
 * the rate 2/3 RCPC code (8.2.3.1) by Viterbi on soft bits, the CRC (8.2.3.3). The synchronization bursts' SCH/HD
 * (SYSINFO, the same each multiframe) when its CRC is bad: its soft bits added to the last one's, then the last two's,
 * decoded again (2 - 3 dB on weak signals).
 */

#include <string.h>

#include "tetra_codec.h"
#include "tetra_phy.h"

#define U_SAMPLE   15                // the time unit: 1/15 sample
#define U_SYM      32                // a symbol
#define U_BURST    (255 * U_SYM)     // a burst: 544 samples
#define HUNT_R2    400               // the y sequence's correlation hunting, at least (r^2, permille) ...
#define COARSE_R2  300               // ... every other sample this, then that on it and either side
#define TRAIN_R2   360               // a locked burst's known symbols, at least
#define FOUND_R2   300               // a hunt's find: all the synchronization burst's known symbols (70), at least
// the y sequence's 19 phase changes (/ 64) spread at least so much (19^2 x their variance; measured 2026-12-23: a
// cell's some 2^23 - 2^24, at -117 dBm too, noise the same; an unmodulated carrier's 0 - 2^20 by its level): a few
// quantisation steps' correlation passed anywhere on a carrier, the hunt took every sample's full checks, more CPU
// than there is (the radio froze for seconds, #695)
#define Y_SPREAD_MIN (1 << 20)
#define TRY_MULTIFRAMES 8            // a find whose BSCH did not decode: kept so long for one that does
#define TRACK      6                 // a burst's timing looked for within +-6/15 sample of where it is due
#define MAX_MISSES 72                // a multiframe's frame 18 at most
#define FORGET_DIV 10                // the equaliser's sums: a burst's weight 0.9 of the next's
#ifndef REBASE_AT
#define REBASE_AT (1u << 24) // samples: the times (x 15) kept within 32 bits
#endif
#define REBASE_BY  (REBASE_AT / 2)   // a multiple of the ring
#define EQ_HALF    (TETRA_EQ / 2)

// 9.4.4.3: the training sequences' symbols (phase changes in pi/4, table 5.1)
static const uint8_t Y_BITS[38] = {1, 1, 0, 0, 0, 0, 0, 1, 1, 0, 0, 1, 1, 1, 0, 0, 1, 1, 1,
                                   0, 1, 0, 0, 1, 1, 1, 0, 0, 0, 0, 0, 1, 1, 0, 0, 1, 1, 1};
static const uint8_t N_BITS[22] = {1, 1, 0, 1, 0, 0, 0, 0, 1, 1, 1, 0, 1, 0, 0, 1, 1, 1, 0, 1, 0, 0};
static const uint8_t P_BITS[22] = {0, 1, 1, 1, 1, 0, 1, 0, 0, 1, 0, 0, 0, 0, 1, 1, 0, 1, 1, 1, 1, 0};
static const uint8_t Q_BITS[22] = {1, 0, 1, 1, 0, 1, 1, 1, 0, 0, 0, 0, 0, 1, 1, 0, 1, 0, 1, 1, 0, 1};

typedef struct {
    int at;    // its first symbol in the burst (0 ..)
    int n;     // symbols
    int8_t s[40];
} known_t;

// a burst kind's known symbols: q11 .. q22 (symbols 0 .. 5), its own training, q1 .. q10 (250 .. 254)
#define KNOWN_PARTS 4
// The tables and work areas: on the radio in the receiver's overlay RAM (tetra_radio.c; not zeroed, set up by
// tetra_phy_init()), the main RAM being full
#if defined(__cskyabi__)
#define WORK __attribute__((section(".tetra_bss")))
#else
#define WORK
#endif

static known_t k_sdb[KNOWN_PARTS] WORK, k_ndb1[KNOWN_PARTS] WORK, k_ndb2[KNOWN_PARTS] WORK;
static int8_t y_sym[19] WORK;
// hunting, from a whole sample: the y sequence's 20 symbol edges (sample, the fraction to the next Q15), its symbols'
// sums (n r, and s)
#define Y_AT 107
static uint16_t y_off[20] WORK;
static uint16_t y_frac[20] WORK;
static int32_t y_ss WORK;
static uint32_t y_k WORK, y_k_coarse WORK; // HUNT_R2, COARSE_R2 / 1000 of the symbols' n r
static uint16_t frac_q15[U_SAMPLE] WORK;
static uint8_t vit_out[16][2] WORK; // the mother code's 4 bits for a state and an input bit
static uint8_t bsch_scr[120] WORK;
static uint8_t cell_scr[432] WORK;  // the cell's scrambling (a block's: the first 216 for a half slot) ...
static uint32_t cell_scr_e30 WORK;  // ... for this extended colour code
static uint16_t viterbi_paths[288] WORK;
static int8_t soft_bits[510] WORK;  // a burst's
static int8_t soft_sum[216] WORK;   // SYSINFO's combined
static int8_t s3_work[432] WORK;    // decode_block()'s
static int8_t full_slot[432] WORK;  // a normal burst's two blocks (training sequence 1: one block of 432 bits)
static uint8_t block_bits[288] WORK;
static uint8_t speech_a[TETRA_SPEECH_BITS] WORK, speech_b[TETRA_SPEECH_BITS] WORK;

static int8_t dphi(uint8_t b1, uint8_t b2)
{
    return b1 ? (b2 ? -3 : -1) : (b2 ? 3 : 1);
}

static void known_from(known_t *k, int at, const uint8_t *bits, int nbits)
{
    k->at = at;
    k->n = nbits / 2;
    for (int i = 0; i < k->n; i++) {
        k->s[i] = dphi(bits[2 * i], bits[2 * i + 1]);
    }
}

static void scrambling(uint32_t e30, uint8_t *out, int n);

static void tables(void)
{
    // the f field (9.4.4.3.1): 4 symbols of (1, 1), 32 of (0, 0), 4 of (1, 1)
    static const uint8_t F_BITS[80] = {1, 1, 1, 1, 1, 1, 1, 1, [72] = 1, 1, 1, 1, 1, 1, 1, 1};
    known_from(&k_sdb[0], 0, &Q_BITS[10], 12);
    known_from(&k_sdb[1], 7, F_BITS, 80);
    known_from(&k_sdb[2], 107, Y_BITS, 38);
    known_from(&k_sdb[3], 250, Q_BITS, 10);
    known_from(&k_ndb1[0], 0, &Q_BITS[10], 12);
    known_from(&k_ndb1[1], 122, N_BITS, 22);
    known_from(&k_ndb1[2], 250, Q_BITS, 10);
    k_ndb1[3].n = 0;
    memcpy(k_ndb2, k_ndb1, sizeof(k_ndb2));
    known_from(&k_ndb2[1], 122, P_BITS, 22);
    y_ss = 0;
    int32_t rr = 0;
    for (int i = 0; i < 19; i++) {
        y_sym[i] = k_sdb[2].s[i];
        y_ss += y_sym[i];
        rr += y_sym[i] * y_sym[i];
    }
    y_k = (uint32_t)((HUNT_R2 * (19 * rr - y_ss * y_ss) + 500) / 1000);
    y_k_coarse = (uint32_t)((COARSE_R2 * (19 * rr - y_ss * y_ss) + 500) / 1000);
    for (int i = 0; i < 20; i++) {
        uint32_t u = (uint32_t)(Y_AT + i) * U_SYM;
        y_off[i] = (uint16_t)(u / U_SAMPLE);
        y_frac[i] = (uint16_t)(((u % U_SAMPLE) * 32768u) / U_SAMPLE);
    }
    for (int f = 0; f < U_SAMPLE; f++) {
        frac_q15[f] = (uint16_t)((f * 32768u) / U_SAMPLE);
    }
    // 8.2.3.1.1: G1 = 1 + D + D^4, G2 = 1 + D^2 + D^3 + D^4, G3 = 1 + D + D^2 + D^4, G4 = 1 + D + D^3 + D^4; the state
    // the last 4 inputs (bit 0 the newest)
    static const uint8_t G[4] = {0x13, 0x1D, 0x17, 0x1B}; // bit j: D^j
    for (int s = 0; s < 16; s++) {
        for (int b = 0; b < 2; b++) {
            uint32_t reg = (uint32_t)b | ((uint32_t)s << 1); // bit j: b(k - j)
            uint8_t v = 0;
            for (int i = 0; i < 4; i++) {
                uint32_t x = reg & G[i];
                x ^= x >> 4;
                x ^= x >> 2;
                x ^= x >> 1;
                v |= (uint8_t)((x & 1) << i);
            }
            vit_out[s][b] = v;
        }
    }
    scrambling(0, bsch_scr, 120);
    cell_scr_e30 = 0xFFFFFFFF;
}

/* ---- the samples ---- */

// the running sum at time t (1/15 sample), linear between samples
static inline int32_t sum_at(const tetra_phy *p, uint32_t t)
{
    uint32_t i = t / U_SAMPLE;
    uint32_t f = t - i * U_SAMPLE;
    uint32_t a = p->ring[i % TETRA_RING];
    uint32_t b = p->ring[(i + 1) % TETRA_RING];
    return (int32_t)a + (((int32_t)(b - a) * (int32_t)frac_q15[f]) >> 15);
}

// the phase change from t to a symbol later (discriminator units x samples)
static inline int32_t dphase(const tetra_phy *p, uint32_t t)
{
    return sum_at(p, t + U_SYM) - sum_at(p, t);
}

// the symbols from t (each U_SYM apart) against s by least squares: the phase change's gain (units a pi/4) and offset
static void corr(const tetra_phy *p, uint32_t t, const int8_t *s, int n, float *gain, float *dc)
{
    float sd = 0, ss = 0;
    float d[40];
    for (int i = 0; i < n; i++) {
        d[i] = (float)dphase(p, t + (uint32_t)(i * U_SYM));
        sd += d[i];
        ss += s[i];
    }
    float md = sd / n, ms = ss / n;
    float c = 0, r = 0;
    for (int i = 0; i < n; i++) {
        c += (d[i] - md) * (s[i] - ms);
        r += (s[i] - ms) * (s[i] - ms);
    }
    *gain = c / r;
    *dc = md - (c / r) * ms;
}

// a burst's known symbols at its start t against the phase changes there, their means out (the frequency offset): the
// sums of the normalised correlation, n times over (integers: no FPU; the phase changes / 16, a click's still in range)
typedef struct {
    int64_t c, e, r; // the correlation n c, the phase changes' n e and the symbols' n r: r^2 = c^2 / (e r)
} corr_t;

static corr_t corr_sums(const tetra_phy *p, uint32_t t, const known_t *k, int parts)
{
    int32_t c = 0, sd = 0, ss = 0, rr = 0;
    int64_t dd = 0;
    int n = 0;
    for (int j = 0; j < parts; j++) {
        for (int i = 0; i < k[j].n; i++) {
            int32_t d = dphase(p, t + (uint32_t)((k[j].at + i) * U_SYM)) / 16;
            int32_t v = k[j].s[i];
            c += d * v;
            sd += d;
            dd += (int64_t)d * d;
            ss += v;
            rr += v * v;
        }
        n += k[j].n;
    }
    corr_t q = {(int64_t)n * c - (int64_t)sd * ss, (int64_t)n * dd - (int64_t)sd * sd, (int64_t)n * rr - (int64_t)ss * ss};
    return q;
}

// Hunting: the y sequence's correlation from sample i0 (the burst's start), r^2 at least k / (its n r) (either sign;
// its sign in *c). 32-bit sums of the phase changes / 64 (a pi/4 is some 50 - 100 of them), the edges' sums interpolated
// once each: the work of every sample while there is no cell
static bool y_hit(const tetra_phy *p, uint32_t i0, uint32_t k, int32_t *c_out)
{
    int32_t edge[20];
    for (int i = 0; i < 20; i++) {
        uint32_t k = i0 + y_off[i];
        uint32_t a = p->ring[k % TETRA_RING];
        uint32_t b = p->ring[(k + 1) % TETRA_RING];
        edge[i] = (int32_t)a + (((int32_t)(b - a) * (int32_t)y_frac[i]) >> 15);
    }
    int32_t c = 0, sd = 0, dd = 0;
    for (int i = 0; i < 19; i++) {
        int32_t d = (edge[i + 1] - edge[i]) >> 6;
        c += d * y_sym[i];
        sd += d;
        dd += d * d;
    }
    int32_t nc = 19 * c - sd * y_ss;
    int32_t ne = 19 * dd - sd * sd;
    *c_out = nc;
    if (ne < Y_SPREAD_MIN) {
        return false;
    }
    // nc^2 >= k ne, both / 1024 (32 bits: |nc| < 2^21, ne < 2^29)
    uint32_t a = (uint32_t)((nc < 0) ? -nc : nc) >> 5;
    return a * a >= ((uint32_t)ne >> 10) * k;
}

// r^2 in permille, the correlation's sign
static int32_t corr_known(const tetra_phy *p, uint32_t t, const known_t *k, int parts)
{
    corr_t q = corr_sums(p, t, k, parts);
    if ((q.e <= 0) || (q.r <= 0)) {
        return 0;
    }
    int64_t den = (q.e * q.r) / 1000;
    if (den <= 0) {
        return 0;
    }
    int32_t v = (int32_t)((q.c * q.c) / den);
    return (q.c < 0) ? -v : v;
}

/* ---- the equaliser ----
 * Integers but for the solving (the CPU's floats are software): its inputs the phase changes / 16 and a constant
 * (EQ_ONE), its weights Q20 (z = sum w a / 2^20, in pi/4: a pi/4 is some 300 - 600 of the inputs, a weight some
 * 2000 - 4000), its sums over the bursts 64 bits. */

#define EQ_ONE   256                // the constant input
#define EQ_SHIFT 12                 // the weights' products to Q8 (2^20 / 2^8)

static void eq_inputs(const tetra_phy *p, uint32_t t, int32_t a[TETRA_EQ + 1])
{
    // dphase(t + (j - EQ_HALF) U_SAMPLE) >> 4: the taps a sample apart share their fractions, two divisions in all
    uint32_t t0 = t - EQ_HALF * U_SAMPLE, t1 = t0 + U_SYM;
    uint32_t i0 = t0 / U_SAMPLE, i1 = t1 / U_SAMPLE;
    int32_t q0 = (int32_t)frac_q15[t0 - i0 * U_SAMPLE], q1 = (int32_t)frac_q15[t1 - i1 * U_SAMPLE];
    for (int j = 0; j < TETRA_EQ; j++) {
        uint32_t a0 = p->ring[(i0 + (uint32_t)j) % TETRA_RING], b0 = p->ring[(i0 + (uint32_t)j + 1) % TETRA_RING];
        uint32_t a1 = p->ring[(i1 + (uint32_t)j) % TETRA_RING], b1 = p->ring[(i1 + (uint32_t)j + 1) % TETRA_RING];
        int32_t s0 = (int32_t)a0 + (((int32_t)(b0 - a0) * q0) >> 15);
        int32_t s1 = (int32_t)a1 + (((int32_t)(b1 - a1) * q1) >> 15);
        a[j] = (s1 - s0) >> 4;
    }
    a[TETRA_EQ] = EQ_ONE;
}

// the phase change in Q8 of pi/4, not wrapped
static int32_t eq_out(const tetra_phy *p, const int32_t a[TETRA_EQ + 1])
{
    int32_t z = 0;
    for (int j = 0; j <= TETRA_EQ; j++) {
        z += p->w[j] * a[j];
    }
    return z >> EQ_SHIFT;
}

static int32_t q20(float w)
{
    float f = w * 1048576.0f;
    return (f > 2e9f) ? 2000000000 : ((f < -2e9f) ? -2000000000 : (int32_t)f);
}

// w from r w = p (Gauss, partial pivoting); false: singular
static bool eq_solve(tetra_phy *p)
{
    enum { M = TETRA_EQ + 1 };
    float a[M][M + 1];
    for (int i = 0; i < M; i++) {
        for (int j = 0; j < M; j++) {
            a[i][j] = (float)p->r[i][j];
        }
        a[i][i] += 1e-3f * (a[i][i] + 1.0f); // a little ridge
        a[i][M] = (float)p->p[i];
    }
    for (int c = 0; c < M; c++) {
        int best = c;
        for (int i = c + 1; i < M; i++) {
            if (__builtin_fabsf(a[i][c]) > __builtin_fabsf(a[best][c])) {
                best = i;
            }
        }
        if (__builtin_fabsf(a[best][c]) < 1e-20f) {
            return false;
        }
        if (best != c) {
            for (int j = 0; j <= M; j++) {
                float s = a[c][j];
                a[c][j] = a[best][j];
                a[best][j] = s;
            }
        }
        for (int i = 0; i < M; i++) {
            if (i == c) {
                continue;
            }
            float f = a[i][c] / a[c][c];
            for (int j = c; j <= M; j++) {
                a[i][j] -= f * a[c][j];
            }
        }
    }
    for (int i = 0; i < M; i++) {
        p->w[i] = q20(a[i][M] / a[i][i]);
    }
    return true;
}

// the equaliser from a gain and an offset alone (the hunt's fit: phase change units a pi/4, the offset in them)
static void eq_start(tetra_phy *p, float gain, float dc)
{
    memset(p->r, 0, sizeof(p->r));
    memset(p->p, 0, sizeof(p->p));
    memset(p->w, 0, sizeof(p->w));
    p->w[EQ_HALF] = q20(16.0f / gain);
    p->w[TETRA_EQ] = q20(-dc / gain / EQ_ONE);
    p->eq_valid = true;
}

/* ---- the codes ---- */

// 8.2.5.2: the scrambling sequence from the extended colour code e(1) .. e(30) (e30 bit 29: e(1))
static void scrambling(uint32_t e30, uint8_t *out, int n)
{
    // the register: bit i is p(k - 1 - i) for the next k
    uint32_t reg = 0;
    for (int k = 0; k >= -29; k--) { // p(k) = e(1 - k)
        int e = (int)((e30 >> (29 - (0 - k))) & 1); // e(1 - k): e(1) is bit 29
        reg |= (uint32_t)e << (0 - k);
    }
    reg |= 3u << 30; // p(-30), p(-31)
    // c: X^1 X^2 X^4 X^5 X^7 X^8 X^10 X^11 X^12 X^16 X^22 X^23 X^26 X^32 (bit i - 1 for X^i)
    const uint32_t taps = (1u << 0) | (1u << 1) | (1u << 3) | (1u << 4) | (1u << 6) | (1u << 7) | (1u << 9) |
                          (1u << 10) | (1u << 11) | (1u << 15) | (1u << 21) | (1u << 22) | (1u << 25) | (1u << 31);
    for (int k = 0; k < n; k++) {
        uint32_t x = reg & taps;
        x ^= x >> 16;
        x ^= x >> 8;
        x ^= x >> 4;
        x ^= x >> 2;
        x ^= x >> 1;
        uint8_t bit = (uint8_t)(x & 1);
        out[k] = bit;
        reg = (reg << 1) | bit;
    }
}

// 8.2.3.3: the CRC of b(1) .. b(k1), compared with the 16 after them
static bool crc_ok(const uint8_t *b, int k1)
{
    uint32_t reg = 0xFFFF;
    for (int i = 0; i < k1; i++) {
        uint32_t fb = ((reg >> 15) & 1) ^ b[i];
        reg = (reg << 1) & 0xFFFF;
        if (fb) {
            reg ^= 0x1021;
        }
    }
    reg ^= 0xFFFF;
    for (int i = 0; i < 16; i++) {
        if (b[k1 + i] != ((reg >> (15 - i)) & 1)) {
            return false;
        }
    }
    return true;
}

// type-5 soft bits (positive: 1) of a block, K of them, scrambled by scr, interleaved by a: the K2 = 2 K / 3 decoded
// bits, tail included (the RCPC code of rate 2/3, Viterbi)
static void decode_block(const int8_t *soft5, int K, int a, const uint8_t *scr, uint8_t *out)
{
    // descrambled, deinterleaved: b3(i) = b4(1 + (a i mod K))
    int8_t *s3 = s3_work;
    int k = 0;
    for (int i = 0; i < K; i++) {
        k += a; // a (i + 1) mod K
        while (k >= K) {
            k -= K;
        }
        int8_t v = soft5[k];
        s3[i] = scr[k] ? (int8_t)-v : v;
    }
    // depunctured: per 2 type-2 bits, mother bits 1, 2, 5 of their 8 (8.2.3.1.3): only G1 and G2 sent, so a branch's
    // metric is one of 4 (its G1, G2 bits); Viterbi over K2 steps
    int k2 = (K * 2) / 3;
    uint16_t *paths = viterbi_paths;
    int32_t m_a[16], m_b[16];
    int32_t *pm = m_a, *nm = m_b;
    for (int st = 0; st < 16; st++) {
        pm[st] = (st == 0) ? 0 : -1000000;
    }
    for (int step = 0; step < k2; step++) {
        int pair = step / 2;
        int32_t v0, v1;
        if ((step & 1) == 0) {
            v0 = s3[3 * pair];     // V(8 pair + 1)
            v1 = s3[3 * pair + 1]; // V(8 pair + 2)
        } else {
            v0 = s3[3 * pair + 2]; // V(8 pair + 5)
            v1 = 0;
        }
        const int32_t bm[4] = {-v0 - v1, v0 - v1, -v0 + v1, v0 + v1}; // by G1 (bit 0), G2 (bit 1)
        // butterflies: states s and s + 8 both go to 2 s (input 0) and 2 s + 1 (input 1); G1 and G2 both have D^0 and
        // D^4, so the other three branches' G1 G2 bits are the first's inverted: its metric negated
        uint16_t dec = 0;
        for (int s0 = 0; s0 < 8; s0++) {
            int32_t x = bm[vit_out[s0][0] & 3];
            int32_t a0 = pm[s0], a1 = pm[s0 | 8];
            int32_t m0 = a0 + x, m1 = a1 - x; // to 2 s: input 0
            int32_t n0 = a0 - x, n1 = a1 + x; // to 2 s + 1: input 1
            if (m1 > m0) {
                nm[2 * s0] = m1;
                dec |= (uint16_t)(1u << (2 * s0));
            } else {
                nm[2 * s0] = m0;
            }
            if (n1 > n0) {
                nm[2 * s0 + 1] = n1;
                dec |= (uint16_t)(2u << (2 * s0));
            } else {
                nm[2 * s0 + 1] = n0;
            }
        }
        paths[step] = dec;
        int32_t *t = pm;
        pm = nm;
        nm = t;
    }
    // the tail: back from state 0
    int s = 0;
    for (int step = k2 - 1; step >= 0; step--) {
        out[step] = (uint8_t)(s & 1);
        int hi = (paths[step] >> s) & 1;
        s = (s >> 1) | (hi << 3);
    }
}

static uint32_t field(const uint8_t *b, int at, int n)
{
    uint32_t v = 0;
    for (int i = 0; i < n; i++) {
        v = (v << 1) | b[at + i];
    }
    return v;
}

/* ---- the bursts ---- */

static int32_t wrap(int32_t zq);
static int nearest(int32_t zq);

// a burst's symbols from start t through the equaliser: z (pi/4 Q8), the soft bits (2 a symbol)
static void symbols(tetra_phy *p, uint32_t t, int8_t soft[510])
{
    for (int k = 0; k < 255; k++) {
        int32_t a[TETRA_EQ + 1];
        eq_inputs(p, t + (uint32_t)(k * U_SYM), a);
        int32_t zq = wrap(eq_out(p, a));
        p->z[k] = (int16_t)zq;
        // table 5.1: B(2k-1) is 1 for a negative change, B(2k) for 3 pi/4; soft: 32 a pi/4
        int32_t s1 = -zq / 8, s2 = ((zq < 0) ? -zq : zq) / 8 - 64;
        soft[2 * k] = (int8_t)((s1 > 127) ? 127 : ((s1 < -127) ? -127 : s1));
        soft[2 * k + 1] = (int8_t)((s2 > 127) ? 127 : ((s2 < -127) ? -127 : s2));
    }
}

// a phase change in Q8 of pi/4 within (-pi, pi]: a click (the discriminator's 2 pi) gone
static int32_t wrap(int32_t zq)
{
    return ((zq + 1023) & 2047) - 1023;
}

static int nearest(int32_t zq)
{
    return (zq >= 512) ? 3 : ((zq >= 0) ? 1 : ((zq >= -512) ? -1 : -3));
}

// the equaliser fitted on this burst too: its known symbols and its sure decisions (within a quarter of the level)
static void eq_update(tetra_phy *p, uint32_t t, const known_t *k, int parts)
{
    for (int i = 0; i <= TETRA_EQ; i++) {
        p->p[i] -= p->p[i] / FORGET_DIV;
        for (int j = 0; j <= TETRA_EQ; j++) {
            p->r[i][j] -= p->r[i][j] / FORGET_DIV;
        }
    }
    int8_t want[255];
    memset(want, 0, sizeof(want));
    for (int sym = 0; sym < 255; sym++) {
        int32_t zq = p->z[sym];
        int d = nearest(zq);
        int32_t err = zq - d * 256;
        if ((err < 64) && (err > -64)) {
            want[sym] = (int8_t)d;
        }
    }
    for (int j = 0; j < parts; j++) {
        for (int i = 0; i < k[j].n; i++) {
            want[k[j].at + i] = k[j].s[i];
        }
    }
    for (int sym = 0; sym < 255; sym++) {
        if (!want[sym]) {
            continue;
        }
        int32_t a[TETRA_EQ + 1];
        eq_inputs(p, t + (uint32_t)(sym * U_SYM), a);
        int32_t e = eq_out(p, a) - want[sym] * 256;
        if ((e > 512) || (e < -512)) {
            continue; // a click: not fitted
        }
        for (int i = 0; i <= TETRA_EQ; i++) {
            p->p[i] += a[i] * want[sym];
            for (int j = i; j <= TETRA_EQ; j++) {
                p->r[i][j] += (int64_t)(a[i] * a[j]);
            }
        }
    }
    for (int i = 0; i <= TETRA_EQ; i++) {
        for (int j = 0; j < i; j++) {
            p->r[i][j] = p->r[j][i];
        }
    }
    int32_t w[TETRA_EQ + 1];
    memcpy(w, p->w, sizeof(w));
    if (!eq_solve(p)) {
        memcpy(p->w, w, sizeof(w));
    }
}

static void train_stats(tetra_phy *p, const known_t *k, int parts)
{
    for (int j = 0; j < parts; j++) {
        for (int i = 0; i < k[j].n; i++) {
            p->stats.train_syms++;
            if (nearest(p->z[k[j].at + i]) != k[j].s[i]) {
                p->stats.train_errs++;
            }
        }
    }
}

// the BSCH of a synchronization burst from its soft bits: SYNC taken (the time line's slot from it); false: CRC bad
static bool bsch(tetra_phy *p, const int8_t *soft)
{
    uint8_t b[80];
    decode_block(&soft[94], 120, 11, bsch_scr, b); // sb(1) .. sb(120): bits 95 .. 214
    if (!crc_ok(b, 60)) {
        return false;
    }
    tetra_cell *c = &p->cell;
    c->system_code = (uint8_t)field(b, 0, 4);
    c->colour_code = (uint8_t)field(b, 4, 6);
    p->tn = (uint8_t)field(b, 10, 2);
    p->fn = (uint8_t)field(b, 12, 5);
    p->mn = (uint8_t)field(b, 17, 6);
    c->sharing_mode = (uint8_t)field(b, 23, 2);
    c->mcc = (uint16_t)field(b, 31, 10);
    c->mnc = (uint16_t)field(b, 41, 14);
    c->sync_valid = true;
    p->tdma_known = true;
    p->e30 = ((uint32_t)c->mcc << 20) | ((uint32_t)c->mnc << 6) | c->colour_code;
    return true;
}

// an SCH/HD block (216 soft bits) with the cell's scrambling: SYSINFO taken. A synchronization burst's (sdb): when its
// CRC is bad, combined with the last ones'
static bool schhd(tetra_phy *p, const int8_t *soft, bool sdb)
{
    if (!p->cell.sync_valid) {
        return false; // its scrambling not known yet
    }
    if (cell_scr_e30 != p->e30) {
        scrambling(p->e30, cell_scr, 432);
        cell_scr_e30 = p->e30;
    }
    uint8_t *b = block_bits;
    decode_block(soft, 216, 101, cell_scr, b);
    bool ok = crc_ok(b, 124);
    if (sdb) {
        int8_t (*last)[216] = p->sysinfo_soft;
        for (int m = 1; (m <= 2) && !ok; m++) {
            int8_t *sum = (int8_t *)soft_sum;
            for (int i = 0; i < 216; i++) {
                int32_t v = soft[i] + last[0][i] + ((m == 2) ? last[1][i] : 0);
                sum[i] = (int8_t)((v > 127) ? 127 : ((v < -127) ? -127 : v));
            }
            decode_block(sum, 216, 101, cell_scr, b);
            ok = crc_ok(b, 124);
        }
        memcpy(last[1], last[0], 216);
        memcpy(last[0], soft, 216);
    }
    if (!ok) {
        p->stats.schhd_bad++;
        return false;
    }
    p->stats.schhd_ok++;
    if ((field(b, 0, 2) != 2) || (field(b, 2, 2) != 0)) {
        if (p->on_signal && p->tdma_known) {
            p->on_signal(p->ctx, b, 124, p->tn); // not a broadcast SYSINFO: signalling
        }
        return true;
    }
    tetra_cell *c = &p->cell;
    c->main_carrier = (uint16_t)field(b, 4, 12);
    c->band = (uint8_t)field(b, 16, 4);
    c->offset = (uint8_t)field(b, 20, 2);
    c->duplex = (uint8_t)field(b, 22, 3);
    c->reverse = (uint8_t)field(b, 25, 1);
    c->ms_txpwr_max = (uint8_t)field(b, 28, 3);
    c->rxlev_access_min = (uint8_t)field(b, 31, 4);
    c->hyperframe_valid = (field(b, 43, 1) == 0);
    c->hyperframe = (uint16_t)field(b, 44, 16);
    c->location_area = (uint16_t)field(b, 82, 14);
    c->subscriber_class = (uint16_t)field(b, 96, 16);
    c->bs_service = (uint16_t)field(b, 112, 12);
    c->sysinfo_valid = true;
    p->stats.sysinfo_ok++;
    return true;
}

// a normal burst with training sequence 1 (one block of 432 bits: SCH/F or TCH/S): on a speech timeslot (not in frame
// 18) its speech tried, on a signalling timeslot SCH/F (8.3.1.4.5: 268 bits, (432, 103), a 16-bit CRC); on one that
// is both SCH/F first unless the call's channel is known (speech_first): the speech's 8-bit CRC alone would pass one
// block in 256. Each Viterbi costs: the caller keeps the masks to the timeslots that matter
static void full(tetra_phy *p, const int8_t *soft)
{
    if (cell_scr_e30 != p->e30) {
        scrambling(p->e30, cell_scr, 432);
        cell_scr_e30 = p->e30;
    }
    memcpy(full_slot, &soft[14], 216);        // bkn1: bits 15 .. 230
    memcpy(&full_slot[216], &soft[282], 216); // bkn2: bits 283 .. 498
    bool speech = p->on_speech && (p->speech_mask & (1u << p->tn)) && (p->fn != 18);
    bool signal = (p->signal_mask & (1u << p->tn)) != 0;
    uint8_t *b = block_bits;
    for (int pass = 0; pass < 2; pass++) {
        if ((pass == 0) == p->speech_first) {
            if (!speech) {
                continue;
            }
            int8_t *s4 = s3_work;
            for (int k = 0; k < 432; k++) {
                s4[k] = cell_scr[k] ? (int8_t)-full_slot[k] : full_slot[k];
            }
            if (tetra_tch_decode(s4, speech_a, speech_b)) {
                p->stats.speech_ok++;
                p->on_speech(p->ctx, p->tn, speech_a, speech_b, true);
                return;
            }
        } else {
            if (!signal) {
                continue;
            }
            decode_block(full_slot, 432, 103, cell_scr, b);
            if (crc_ok(b, 268)) {
                p->stats.schf_ok++;
                if (p->on_signal) {
                    p->on_signal(p->ctx, b, 268, p->tn);
                }
                return;
            }
        }
    }
    if (speech) {
        p->stats.speech_bad++;
        p->on_speech(p->ctx, p->tn, speech_a, speech_b, false); // lost: concealed
    }
}

static void next_slot(tetra_phy *p)
{
    if (++p->tn < 4) {
        return;
    }
    p->tn = 0;
    if (++p->fn <= 18) {
        return;
    }
    p->fn = 1;
    p->mn = (uint8_t)((p->mn % 60) + 1);
}

// a locked burst due at p->next: its kind, its timing, its symbols and blocks
static void burst(tetra_phy *p)
{
    int8_t *soft = soft_bits;
    uint32_t t = p->next;
    // its kind by its known symbols where it is due (the tail bits and training sequence: 22 symbols at least)
    int32_t sign = p->inverted ? -1 : 1;
    int32_t cy = sign * corr_known(p, t, k_sdb, KNOWN_PARTS);
    int32_t cn = sign * corr_known(p, t, k_ndb1, 3);
    int32_t cp = sign * corr_known(p, t, k_ndb2, 3);
    const known_t *k = k_sdb;
    int parts = KNOWN_PARTS;
    int32_t best = cy;
    int kind = 0;
    if (cn > best) {
        best = cn;
        k = k_ndb1;
        parts = 3;
        kind = 1;
    }
    if (cp > best) {
        best = cp;
        k = k_ndb2;
        parts = 3;
        kind = 2;
    }
    // where a synchronization burst is: by the TDMA once known, else where the next ones can be from the hunt's
    bool due;
    if (p->tdma_known) {
        due = (p->fn == 18) && (p->tn == (uint8_t)(3 - ((p->mn + 1) % 4)));
    } else {
        uint16_t q = ++p->since_sdb;
        due = ((q % 71) == 0) || ((q > 4) && (((q - 4) % 71) == 0));
        if (q > TRY_MULTIFRAMES * 71 + 4) {
            p->locked = false; // no BSCH decoded: hunting again
            p->next += U_BURST;
            return;
        }
    }
    bool weak = (best < TRAIN_R2);
    if (due) {
        k = k_sdb;
        parts = KNOWN_PARTS;
        kind = 0;
        weak = (cy < TRAIN_R2);
    }
    if (weak && (++p->misses >= MAX_MISSES)) {
        p->locked = false;
        p->tdma_known = false;
        p->stats.lost++;
        p->next += U_BURST;
        return;
    }
    if (weak && !due) {
        p->next += U_BURST;
        next_slot(p);
        return;
    }
    if (!weak) {
        p->misses = 0;
    }
    // the timing: the best correlation of all its known symbols within +-TRACK
    int32_t bc = -2000;
    int bd = 0;
    for (int d = -TRACK; d <= TRACK; d++) {
        int32_t c = sign * corr_known(p, t + (uint32_t)d, k, parts);
        if (c > bc) {
            bc = c;
            bd = d;
        }
    }
    t += (uint32_t)bd;
    // a place a synchronization burst may be (the TDMA not known) and nothing seen there: its BSCH tried, no more
    bool trial = due && weak && !p->tdma_known;
    if (!trial) {
        p->stats.bursts++;
    }
    // the symbols of the bursts with blocks decoded (the CPU's floats are software): the equaliser fitted on the
    // synchronization bursts (70 known symbols)
    if ((kind == 0) && !trial) {
        if (!p->tdma_known) {
            // the hunt's fit came with a BSCH that did not decode: this burst's alone
            memset(p->r, 0, sizeof(p->r));
            memset(p->p, 0, sizeof(p->p));
        }
        symbols(p, t, soft);
        eq_update(p, t, k, parts);
    }
    // a normal burst with training sequence 1 decoded once the cell is known, on a timeslot something above takes
    // (its symbols alone cost more than its Viterbi)
    uint8_t bit = (uint8_t)(1u << p->tn);
    bool slot_wanted = (p->on_signal && (p->signal_mask & bit)) ||
                       (p->on_speech && (p->speech_mask & bit) && (p->fn != 18));
    bool full_slot_wanted = (kind == 1) && p->tdma_known && p->cell.sync_valid && slot_wanted;
    if ((kind != 1) || full_slot_wanted) {
        symbols(p, t, soft);
        if (!trial) {
            train_stats(p, k, parts);
        }
    }
    if (kind == 0) {
        bool ok = bsch(p, soft);
        if (!trial || ok) {
            p->stats.sync_bursts++;
        }
        if (ok) {
            p->stats.sync_ok++;
        }
        schhd(p, &soft[282], true); // bkn2: bits 283 .. 498
    } else if (kind == 2) {
        // training sequence 2: two half slots, signalling (or on a speech timeslot the first stolen: STCH, the
        // second speech frame B, not decoded: both frames concealed)
        schhd(p, &soft[14], false); // bkn1: bits 15 .. 230
        schhd(p, &soft[282], false);
        if (p->on_speech && (p->speech_mask & (1u << p->tn)) && (p->fn != 18) && p->tdma_known) {
            p->on_speech(p->ctx, p->tn, speech_a, speech_b, false);
        }
    } else if (full_slot_wanted) {
        full(p, soft);
    }
    // the next one: a burst on from the timing found, half the move kept (the samples' clock against the cell's)
    p->next = t - (uint32_t)(bd / 2) + U_BURST;
    next_slot(p);
}

// hunting from p->next: true once locked
static bool hunt(tetra_phy *p, uint32_t have_u)
{
    p->next -= p->next % U_SAMPLE; // from a whole sample
    // the y sequence's last symbol and a burst after the start for the decoding
    while ((p->next + U_BURST + (TETRA_EQ + 2) * U_SAMPLE) < have_u) {
        uint32_t i = p->next / U_SAMPLE;
        int32_t yc;
        if (!y_hit(p, i, y_k_coarse, &yc)) {
            p->next += 2 * U_SAMPLE;
            continue;
        }
        int found = 2;
        for (int d = -1; d <= 1; d++) {
            if (y_hit(p, i + (uint32_t)d, y_k, &yc)) {
                found = d;
                break;
            }
        }
        if (found == 2) {
            p->next += 2 * U_SAMPLE;
            continue;
        }
        uint32_t t0 = (i + (uint32_t)found) * U_SAMPLE;
        p->next = t0;
        // the best within a sample either side, by the whole burst's known symbols
        int32_t bc = -2000;
        int bd = 0;
        for (int d = -U_SAMPLE; d <= U_SAMPLE; d++) {
            int32_t q = corr_known(p, t0 + (uint32_t)d, k_sdb, KNOWN_PARTS);
            q = (yc < 0) ? -q : q; // the discriminator's polarity
            if (q > bc) {
                bc = q;
                bd = d;
            }
        }
        if (bc < FOUND_R2) {
            p->next = (i + 2) * U_SAMPLE; // noise: the y sequence's 19 symbols alone matched
            continue;
        }
        uint32_t t = t0 + (uint32_t)bd;
        float g, dc;
        corr(p, t + 107 * U_SYM, y_sym, 19, &g, &dc);
        eq_start(p, g, dc);
        int8_t *soft = soft_bits;
        symbols(p, t, soft);
        eq_update(p, t, k_sdb, KNOWN_PARTS);
        symbols(p, t, soft);
        if (bsch(p, soft)) {
            p->stats.hunts++;
            p->stats.sync_bursts++;
            p->stats.sync_ok++;
            p->stats.bursts++;
            train_stats(p, k_sdb, KNOWN_PARTS);
            schhd(p, &soft[282], true);
        } else {
            p->tdma_known = false; // its timing kept: the BSCH tried again at the next ones (burst())
            p->since_sdb = 0;
        }
        p->locked = true;
        p->inverted = (yc < 0);
        p->misses = 0;
        p->next = t + U_BURST;
        next_slot(p);
        return true;
    }
    return false;
}

void tetra_phy_init(tetra_phy *p)
{
    tables();
    memset(p, 0, sizeof(*p));
    p->next = (EQ_HALF + 3) * U_SAMPLE;
    p->signal_mask = 0x0F;
}

void tetra_phy_samples(tetra_phy *p, const int16_t *x, int n)
{
    p->clock_part = (uint16_t)(p->clock_part + n);
    while (p->clock_part >= U_BURST / U_SAMPLE) {
        p->clock_part = (uint16_t)(p->clock_part - U_BURST / U_SAMPLE);
        p->clock++;
    }
    for (int i = 0; i < n; i++) {
        p->sum += (uint32_t)(int32_t)x[i];
        p->ring[p->n % TETRA_RING] = p->sum;
        p->n++;
    }
    uint32_t have_u = (p->n - 1) * U_SAMPLE;
    uint32_t oldest_u = (p->n > TETRA_RING) ? (p->n - TETRA_RING + 2) * U_SAMPLE : 0;
    if ((int32_t)(p->next - oldest_u) < (int32_t)((EQ_HALF + 2) * U_SAMPLE)) {
        // fell behind the ring: start again from the oldest samples kept
        if (p->locked) {
            p->locked = false;
            p->tdma_known = false;
            p->stats.lost++;
        }
        p->next = oldest_u + (uint32_t)((EQ_HALF + 3) * U_SAMPLE);
    }
    if (!p->locked) {
        if (!hunt(p, have_u)) {
            goto rebase;
        }
    }
    while (p->locked && ((p->next + U_BURST + (TETRA_EQ + TRACK) * U_SAMPLE) < have_u)) {
        burst(p);
    }
rebase:
    if (p->n >= REBASE_AT) {
        p->n -= REBASE_BY;
        p->next -= REBASE_BY * U_SAMPLE;
    }
}
