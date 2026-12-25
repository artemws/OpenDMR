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
 * OpenDMR, service: the TETRA speech decoder (tetra_codec.h, #669). From ETSI EN 300 395-2 V1.3.1.
 *
 * The channel (clause 5.5): the 432 bits of a slot are a (24, 18) matrix transposed (5.5.3); the first 102 the two
 * frames' class 0 bits as they are, the rest the class 1 bits (112) and the class 2 bits (60, their CRC: 7 bits of
 * 1 + X^3 + X^7 and a parity bit, 4 tail bits) through a 16-state code of rate 1/3 (5.4.3.1), punctured to 8/12 and
 * then 8/18: decoded by Viterbi on the soft bits. Table 5's order puts the frames' bits back.
 *
 * The speech (clause 4.2.3): 30 ms frames of 4 subframes (60 samples). The LSPs from the split VQ (3 + 3 + 4,
 * 26 bits), interpolated for the subframes (22) and turned into the LP filter A(z) (Q12); the adaptive codebook from
 * the past excitation at the pitch lag (1/3 sample resolution: our own interpolating filter); the algebraic code (4
 * pulses, one sign, a shift) through the shaping filter F(z) = A(z/0.75) / A(z/0.85) with the pitch sharpened (0.8);
 * the two gains from their 6-bit VQ in the energy domain, predicted from the last subframe's; the excitation through
 * 1 / A(z). The fixed-point formats follow the standard's description; the arithmetic is written plainly (32 and 64-bit
 * sums, saturated where the standard's 16-bit values would).
 */

#include <string.h>

#include "tetra_codec.h"

#if defined(__cskyabi__)
#define WORK __attribute__((section(".tetra_bss"))) // tetra_phy.c: the receiver's overlay RAM
#else
#define WORK
#endif

/* ---- fixed point ---- */

static inline int16_t sat16(int32_t x)
{
    return (int16_t)((x > 32767) ? 32767 : ((x < -32768) ? -32768 : x));
}

static inline int32_t sat32(int64_t x)
{
    return (int32_t)((x > 2147483647LL) ? 2147483647LL : ((x < -2147483648LL) ? -2147483648LL : x));
}

// round(a * b) for Q15 b (the standard's round(L_mult(a, b)))
static inline int16_t mul_r(int16_t a, int16_t b)
{
    return sat16((int32_t)(((int64_t)a * b * 2 + 0x8000) >> 16));
}

// log2(x) of x > 0, Q16 (a table of 33 points, linear between)
static const uint16_t LOG2_TAB[33] = {0,     1455,  2866,  4236,  5568,  6863,  8124,  9352,  10549, 11716, 12855,
                                      13968, 15055, 16117, 17156, 18173, 19168, 20143, 21098, 22034, 22952, 23852,
                                      24736, 25604, 26455, 27292, 28114, 28922, 29717, 30498, 31267, 32024, 32767};
static const uint16_t POW2_TAB[33] = {16384, 16743, 17109, 17484, 17867, 18258, 18658, 19066, 19484, 19911, 20347,
                                      20792, 21247, 21713, 22188, 22674, 23170, 23678, 24196, 24726, 25268, 25821,
                                      26386, 26964, 27554, 28158, 28774, 29405, 30048, 30706, 31379, 32066, 32767};

static int32_t log2_q16(uint32_t x)
{
    if (x == 0) {
        return 0;
    }
    int e = 31;
    while (!(x & 0x80000000u)) {
        x <<= 1;
        e--;
    }
    uint32_t i = (x >> 26) & 31;     // the 5 bits after the leading one
    uint32_t a = (x >> 11) & 0x7FFF; // the next 15: between the points
    int32_t y = LOG2_TAB[i] + (int32_t)(((int32_t)(LOG2_TAB[i + 1] - LOG2_TAB[i]) * (int32_t)a) >> 15); // Q15
    return (e << 16) + 2 * y;
}

// 2^(x / 2^15) for x Q15 (integer part and fraction): the value as an integer, rounded
static int32_t pow2_q15(int32_t x)
{
    int32_t e = x >> 15; // floor
    uint32_t f = (uint32_t)(x & 0x7FFF);
    uint32_t i = f >> 10, a = f & 0x3FF;
    int64_t m = ((int64_t)POW2_TAB[i] << 10) + (int64_t)(POW2_TAB[i + 1] - POW2_TAB[i]) * a; // 2^f, Q24
    int sh = 24 - (int)e;
    if (sh <= 0) {
        return sat32(m << -sh);
    }
    if (sh >= 62) {
        return 0;
    }
    return (int32_t)((m + ((int64_t)1 << (sh - 1))) >> sh);
}

/* ---- the LP filter ---- */

// 1 / A(z) (A Q12) over lg samples: x, y may be the same; mem the last 10 outputs (kept if update)
static void syn_filt(const int16_t a[11], const int16_t *x, int16_t *y, int lg, int16_t mem[10], bool update)
{
    int16_t tmp[10 + 64];
    memcpy(tmp, mem, sizeof(int16_t) * 10);
    int16_t *yy = &tmp[10];
    for (int i = 0; i < lg; i++) {
        // in 32 bits (the CPU has no 64-bit multiply): the products / 8, at most 2^27 each, so 11 of them fit
        int32_t s = (int32_t)x[i] << 9;
        for (int j = 1; j <= 10; j++) {
            s -= ((int32_t)a[j] * yy[i - j]) >> 3;
        }
        yy[i] = sat16((s + (1 << 8)) >> 9);
    }
    memcpy(y, yy, sizeof(int16_t) * (unsigned)lg);
    if (update) {
        memcpy(mem, &yy[lg - 10], sizeof(int16_t) * 10);
    }
}

// one of the two LSP polynomials (the odd or even LSPs, every other from lsp): f[0 .. 5], Q24
static void lsp_pol(const int16_t *lsp, int32_t f[6])
{
    // f(i) = 2 f(i - 2) - 2 q f(i - 1), then f(j) += f(j - 2) - 2 q f(j - 1) for j = i - 1 .. 2, f(1) -= 2 q; q the
    // i-th LSP of the polynomial (every other)
    f[0] = 1 << 24;
    f[1] = -(int32_t)lsp[0] * 1024;
    for (int i = 2; i <= 5; i++) {
        int16_t q = lsp[2 * (i - 1)];
        f[i] = 2 * f[i - 2] - (int32_t)(((int64_t)f[i - 1] * q) >> 15) * 2;
        for (int j = i - 1; j >= 2; j--) {
            f[j] += f[j - 2] - (int32_t)(((int64_t)f[j - 1] * q) >> 15) * 2;
        }
        f[1] -= (int32_t)q * 1024;
    }
}

// the LSPs (Q15) to A(z) (Q12), 4.2.2.2
static void lsp_az(const int16_t lsp[10], int16_t a[11])
{
    int32_t f1[6], f2[6];
    lsp_pol(&lsp[0], f1);
    lsp_pol(&lsp[1], f2);
    for (int i = 5; i > 0; i--) {
        f1[i] += f1[i - 1];
        f2[i] -= f2[i - 1];
    }
    a[0] = 4096;
    for (int i = 1, j = 10; i <= 5; i++, j--) {
        a[i] = (int16_t)(((int64_t)f1[i] + f2[i] + 4096) >> 13);
        a[j] = (int16_t)(((int64_t)f1[i] - f2[i] + 4096) >> 13);
    }
}

// A(z / gamma): a_exp[i] = a[i] gamma^i (fac[i - 1] = gamma^i, Q15)
static void pond_ai(const int16_t a[11], const int16_t fac[10], int16_t a_exp[11])
{
    a_exp[0] = a[0];
    for (int i = 1; i <= 10; i++) {
        a_exp[i] = mul_r(a[i], fac[i - 1]);
    }
}

/* ---- the decoder ---- */

#define L_FRAME  240
#define L_SUBFR  60
#define PIT_MIN  20
#define PIT_MAX  143
#define L_INTER  15
#define EXC_PAST (PIT_MAX + L_INTER)

static const int16_t LSP_INIT[10] = {30000, 26000, 21000, 15000, 8000, 0, -8000, -15000, -21000, -26000};
// the noise (shaping) filter's factors: 0.75^i, 0.85^i (Q15), set by tetra_acelp_init()
static int16_t fac3[10] WORK, fac4[10] WORK;

// the adaptive codebook's interpolation at 1/3 sample (x[-1 / 3] from x[-16] .. x[15]): a Hamming windowed sinc, Q15
static const int16_t INTER_1_3[32] = {-49,  66,   -96,   141,   -202,  284,  -390, 525,  -696, 917,  -1207,
                                      1607, -2198, 3191,  -5295, 13499, 27074, -6675, 3698, -2467, 1776, -1325,
                                      1004, -764,  577,   -431,  317,   -227, 159,  -109, 75,   -54};

void tetra_acelp_init(tetra_acelp_t *d)
{
    memset(d, 0, sizeof(*d));
    memcpy(d->lsp_old, LSP_INIT, sizeof(LSP_INIT));
    d->old_t0 = 60;
    fac3[0] = 24576; // 0.75
    fac4[0] = 27853; // 0.85
    for (int i = 1; i < 10; i++) {
        fac3[i] = mul_r(fac3[i - 1], 24576);
        fac4[i] = mul_r(fac4[i - 1], 27853);
    }
}

// the frame's parameters from its bits (B1 first, each parameter's MSB first): 3 LSP indices, then per subframe the
// pitch (8 or 5 bits), the code (14), its sign (1), its shift (1), the gains (6)
static void params(const uint8_t *bits, int16_t prm[23])
{
    static const uint8_t N[23] = {8, 9, 9, 8, 14, 1, 1, 6, 5, 14, 1, 1, 6, 5, 14, 1, 1, 6, 5, 14, 1, 1, 6};
    for (int i = 0; i < 23; i++) {
        int v = 0;
        for (int k = 0; k < N[i]; k++) {
            v = (v << 1) | (*bits++ & 1);
        }
        prm[i] = (int16_t)v;
    }
}

// the LSPs from the split VQ: kept apart where they come too close; out of order: the last frame's
static void lsp_decode(const int16_t *ind, int16_t lsp[10], const int16_t old[10])
{
    memcpy(&lsp[0], &tetra_lsp_cb1[ind[0] * 3], 3 * sizeof(int16_t));
    memcpy(&lsp[3], &tetra_lsp_cb2[ind[1] * 3], 3 * sizeof(int16_t));
    memcpy(&lsp[6], &tetra_lsp_cb3[ind[2] * 4], 4 * sizeof(int16_t));
    static const int16_t GAP[2][2] = {{2, 917}, {5, 1245}}; // 50 Hz near 1000 and 1600 Hz
    for (int g = 0; g < 2; g++) {
        int i = GAP[g][0];
        int32_t t = GAP[g][1] - lsp[i] + lsp[i + 1];
        if (t > 0) {
            t >>= 1;
            lsp[i] = sat16(lsp[i] + t);
            lsp[i + 1] = sat16(lsp[i + 1] - t);
        }
    }
    for (int i = 0; i < 9; i++) {
        if (lsp[i] <= lsp[i + 1]) {
            memcpy(lsp, old, 10 * sizeof(int16_t));
            return;
        }
    }
}

// the adaptive codebook vector: the past excitation at lag t0 (frac: 0, +1 or -1 third)
static void pred_lt(int16_t *exc, int t0, int frac)
{
    for (int i = 0; i < L_SUBFR; i++) {
        const int16_t *x = &exc[i - t0];
        if (frac == 0) {
            exc[i] = x[0];
            continue;
        }
        // in 32 bits: the products / 2 (the taps' sum 77095 times 2^15 / 2 fits)
        int32_t s = 0;
        if (frac > 0) { // x[-1/3 + ...]: the table as it is from x[-16]
            for (int k = 0; k < 32; k++) {
                s += ((int32_t)x[k - 16] * INTER_1_3[k]) >> 1;
            }
        } else { // -1: mirrored, from x[-15]
            for (int k = 0; k < 32; k++) {
                s += ((int32_t)x[k - 15] * INTER_1_3[31 - k]) >> 1;
            }
        }
        exc[i] = sat16((s + 0x2000) >> 14);
    }
}

// the algebraic code: pulses at 4 positions (i0 +sqrt 2, i1 -, i2 +, i3 -; i2, i3 at 60 / 62: none), shifted by one
// or not, the sign over all, convolved with F (which has 64 zeros before it): Q12
static void code_decode(int index, int sign, int shift, const int16_t *f, int16_t code[L_SUBFR])
{
    int pos0 = (index & 31) << 1;
    int pos1 = ((index & 224) >> 2) + 2;
    int pos2 = ((index & 1792) >> 5) + 4;
    int pos3 = ((index & 14336) >> 8) + 6;
    f -= shift;
    for (int i = 0; i < L_SUBFR; i++) {
        int32_t s = (int32_t)f[i - pos0] * 2896 - ((int32_t)f[i - pos1] << 11) + ((int32_t)f[i - pos2] << 11) -
                    ((int32_t)f[i - pos3] << 11); // Q23
        if (sign) {
            s = -s;
        }
        code[i] = (int16_t)(sat32((int64_t)s * 32) >> 16);
    }
}

// the energy of A(z)'s 60 sample impulse response, h(0) = 1 in Q10
static uint32_t lpc_gain(const int16_t a[11])
{
    int16_t h[L_SUBFR];
    int16_t mem[10];
    memset(h, 0, sizeof(h));
    memset(mem, 0, sizeof(mem));
    h[0] = 1024;
    syn_filt(a, h, h, L_SUBFR, mem, false);
    uint64_t e = 0;
    for (int i = 0; i < L_SUBFR; i++) {
        e += (uint64_t)((int32_t)h[i] * h[i]);
    }
    return (e > 0x7FFFFFFF) ? 0x7FFFFFFF : (uint32_t)e;
}

// the two gains (pitch Q12, code Q0) from the 6-bit index, predicted from the last subframe's energies (4.2.3.1.4)
static void gains(tetra_acelp_t *d, int index, bool bad, const int16_t a[11], const int16_t *plt,
                  const int16_t code[L_SUBFR], int16_t *gain_pit, int16_t *gain_cod)
{
    // the energies in log2 Q8: of the adaptive vector and of the code through 1 / A(z) (A's gain)
    int32_t lpc = log2_q16(lpc_gain(a));
    uint64_t ep = 1, ec = 0;
    for (int i = 0; i < L_SUBFR; i++) {
        ep += (uint64_t)((int32_t)plt[i] * plt[i]);
        ec += (uint64_t)((int32_t)code[i] * code[i]);
    }
    if (ep > 0x7FFFFFFF) {
        ep = 0x7FFFFFFF;
    }
    if (ec > 0x7FFFFFFF) {
        ec = 0x7FFFFFFF;
    }
    // in the standard's scaling (Q8, lpc Q20): log2(E) + log2(lpc) - 32 + 6.68 for the pitch, log2(E / 2^16) +
    // log2(lpc) - 16 - 17.32 for the code (Q12: its squares Q24)
    int32_t ener_plt = (log2_q16((uint32_t)ep) + lpc - (32 << 16) + (1710 << 8)) >> 8;
    int32_t ener_c = (log2_q16((uint32_t)(ec >> 16)) + lpc - (16 << 16) - (4434 << 8)) >> 8;
    if (bad) {
        d->last_ener_pit = (int16_t)((d->last_ener_pit > 128) ? d->last_ener_pit - 128 : 0);
        d->last_ener_cod = (int16_t)((d->last_ener_cod > 128) ? d->last_ener_cod - 128 : 0);
    } else {
        int32_t pp = d->last_ener_pit / 2 + d->last_ener_cod / 4 - 768; // 0.5 pit + 0.25 cod - 3, Q8
        int32_t pc = d->last_ener_cod / 2 + d->last_ener_pit / 4 - 768;
        pp = (pp < 0) ? 0 : pp;
        pc = (pc < 0) ? 0 : pc;
        int32_t lp = tetra_gain_cb[2 * index] + pp, lc = tetra_gain_cb[2 * index + 1] + pc;
        d->last_ener_pit = (int16_t)((lp > 6912) ? 6912 : lp); // 27, 25: limits against errors
        d->last_ener_cod = (int16_t)((lc > 6400) ? 6400 : lc);
    }
    // gain_pit = 2^((last_pit - ener_plt) / 2) Q12 (at most 1.2); gain_cod = 2^((last_cod - ener_c) / 2)
    int32_t gp = pow2_q15(((d->last_ener_pit - ener_plt) << 6) + (12 << 15));
    *gain_pit = (int16_t)((gp > 4915) ? 4915 : gp);
    int32_t gc = pow2_q15((d->last_ener_cod - ener_c) << 6);
    *gain_cod = sat16(gc);
}

void tetra_acelp_decode(tetra_acelp_t *d, const uint8_t bits[TETRA_SPEECH_BITS], bool bad,
                        int16_t out[TETRA_SPEECH_SAMPLES])
{
    int16_t prm[23], lsp_new[10], a_t[4][11];
    int16_t *exc = &d->old_exc[EXC_PAST];
    if (!bad) {
        params(bits, prm);
        lsp_decode(prm, lsp_new, d->lsp_old);
        memcpy(d->old_prm, prm, sizeof(prm));
    } else {
        memcpy(lsp_new, d->lsp_old, sizeof(lsp_new));
        memcpy(prm, d->old_prm, sizeof(prm));
    }
    // the LSPs of the 4 subframes: 3/4, 1/2, 1/4 of the last frame's, then this frame's
    for (int s = 0; s < 3; s++) {
        int16_t lsp[10];
        int32_t fo = 24576 - 8192 * s, fn = 8192 + 8192 * s;
        for (int i = 0; i < 10; i++) {
            lsp[i] = (int16_t)(((int32_t)d->lsp_old[i] * fo + (int32_t)lsp_new[i] * fn) >> 15);
        }
        lsp_az(lsp, a_t[s]);
    }
    lsp_az(lsp_new, a_t[3]);
    memcpy(d->lsp_old, lsp_new, sizeof(lsp_new));

    const int16_t *p = &prm[3];
    int t0 = d->old_t0, t0_frac = 0, t0_min = 0;
    for (int sf = 0; sf < 4; sf++) {
        int i_subfr = sf * L_SUBFR;
        int index = *p++;
        if (sf == 0) {
            if (!bad) {
                if (index < 197) {
                    t0 = (index + 2) / 3 + 19;
                    t0_frac = index - t0 * 3 + 58;
                } else {
                    t0 = index - 112;
                    t0_frac = 0;
                }
            } else {
                t0 = d->old_t0;
                t0_frac = 0;
            }
            t0_min = (t0 - 5 < PIT_MIN) ? PIT_MIN : t0 - 5;
            if (t0_min + 9 > PIT_MAX) {
                t0_min = PIT_MAX - 9;
            }
        } else if (!bad) {
            int i = (index + 2) / 3 - 1;
            t0 = t0_min + i;
            t0_frac = index - 2 - i * 3;
        }
        pred_lt(&exc[i_subfr], t0, t0_frac);

        // the shaping filter F: A(z/0.75) / A(z/0.85), its first 60 samples, the pitch sharpened (0.8)
        int16_t zf[64 + L_SUBFR], ap3[11], ap4[11], code[L_SUBFR];
        int16_t *f = &zf[64];
        memset(zf, 0, sizeof(zf));
        pond_ai(a_t[sf], fac3, ap3);
        pond_ai(a_t[sf], fac4, ap4);
        memcpy(f, ap3, sizeof(ap3));
        int16_t fmem[10];
        memset(fmem, 0, sizeof(fmem));
        syn_filt(ap4, f, f, L_SUBFR, fmem, false);
        for (int i = t0; i < L_SUBFR; i++) {
            f[i] = sat16(f[i] + (((int32_t)f[i - t0] * 26216) >> 15));
        }
        int cindex = *p++;
        int sign = *p++;
        int shift = *p++;
        code_decode(cindex, sign, shift, f, code);

        int16_t gain_pit, gain_cod;
        gains(d, *p++, bad, a_t[sf], &exc[i_subfr], code, &gain_pit, &gain_cod);
        for (int i = 0; i < L_SUBFR; i++) {
            int32_t s = (((int32_t)exc[i + i_subfr] * gain_pit) >> 1) + (((int32_t)code[i] * gain_cod) >> 1);
            exc[i + i_subfr] = sat16((s + 1024) >> 11);
        }
        syn_filt(a_t[sf], &exc[i_subfr], &out[i_subfr], L_SUBFR, d->mem_syn, true);
    }
    memmove(d->old_exc, &d->old_exc[L_FRAME], EXC_PAST * sizeof(int16_t));
    d->old_t0 = (int16_t)t0;
    // the post-processing: times 2
    for (int i = 0; i < L_FRAME; i++) {
        out[i] = sat16(out[i] * 2);
    }
}

/* ---- the channel (clause 5.5) ---- */

// table 5: the sensitivity classes' bits (their numbers in a frame, 1 ..), each A then B
static const uint8_t CLASS0[51] = {35,  36,  37,  38,  39,  40,  41,  42,  43,  47,  48,  56,  61,
                                   62,  63,  64,  65,  66,  67,  68,  69,  70,  74,  75,  83,  88,
                                   89,  90,  91,  92,  93,  94,  95,  96,  97,  101, 102, 110, 115,
                                   116, 117, 118, 119, 120, 121, 122, 123, 124, 128, 129, 137};
static const uint8_t CLASS1[56] = {58, 85, 112, 54, 81, 108, 135, 50,  77,  104, 131, 45,  72,  99,
                                   126, 55, 82, 109, 136, 5,  13,  34,  8,   16,  17,  22,  23,  24,
                                   25, 26, 6,   14,  7,   15, 60,  87,  114, 46,  73,  100, 127, 44,
                                   71, 98, 125, 33,  49,  76, 103, 130, 59,  86,  113, 57,  84,  111};
static const uint8_t CLASS2[30] = {18, 19, 20, 21, 31, 32, 53, 80, 107, 134, 1,  2,   3,   4,   9,
                                   10, 11, 12, 27, 28, 29, 30, 52, 79,  106, 133, 51, 78, 105, 132};

#define C1_BITS 112
#define C2_BITS (60 + 8 + 4)
#define STEPS   (C1_BITS + C2_BITS)

static uint16_t tch_paths[STEPS] WORK;

// the mother code's three outputs (G1 = 1 + D + D^2 + D^3 + D^4, G2 = 1 + D + D^3 + D^4, G3 = 1 + D^2 + D^4) for the
// state s (the last 4 inputs, bit 0 the newest) and the input b: bit i - 1 for Gi
static const uint8_t MOTHER_OUT[16][2] = {{0, 7}, {3, 4}, {5, 2}, {6, 1}, {3, 4}, {0, 7}, {6, 1}, {5, 2}, {7, 0}, {4, 3}, {2, 5}, {1, 6}, {4, 3}, {7, 0}, {1, 6}, {2, 5}};
static int8_t tch_s3[432] WORK; // the type-3 soft bits

// the 7 bits of X^7 I(X) mod (1 + X^3 + X^7), I(X) = c(1) + c(2) X + ..., and the parity of all: f(0) first
static void crc8(const uint8_t *c, int n, uint8_t f[8])
{
    uint8_t r[7] = {0}; // the remainder, r[d]: of X^d
    // X^7 I(X): feed c(n) first (the highest degree), each step a multiplication by X mod G
    for (int k = n - 1; k >= 0; k--) {
        uint8_t top = r[6];
        for (int d = 6; d > 0; d--) {
            r[d] = r[d - 1];
        }
        r[0] = 0;
        if (top) { // X^7 = 1 + X^3
            r[0] ^= 1;
            r[3] ^= 1;
        }
        // + c(k) X^7 = c(k) (1 + X^3)
        if (c[k]) {
            r[0] ^= 1;
            r[3] ^= 1;
        }
    }
    uint8_t par = 0;
    for (int k = 0; k < n; k++) {
        par ^= c[k];
    }
    for (int d = 0; d < 7; d++) {
        f[d] = r[d];
        par ^= r[d];
    }
    f[7] = par;
}

bool tetra_tch_decode(const int8_t soft4[432], uint8_t frame_a[TETRA_SPEECH_BITS],
                      uint8_t frame_b[TETRA_SPEECH_BITS])
{
    // the type-3 bits: the matrix transposed back, C3(line 18 + col) = C4(col 24 + line)
    int8_t *s3 = tch_s3;
    for (int line = 0, k = 0; line < 24; line++) {
        for (int col = 0; col < 18; col++) {
            s3[k++] = soft4[col * 24 + line];
        }
    }
    for (int i = 0; i < 51; i++) {
        frame_a[CLASS0[i] - 1] = (s3[2 * i] > 0);
        frame_b[CLASS0[i] - 1] = (s3[2 * i + 1] > 0);
    }
    // Viterbi over the punctured code: class 1 at 8/12 (per two steps G1 G2, G1), class 2 at 8/18 (per four steps
    // G1 G2 G3, G1 G2, G1 G2, G1 G2); a branch's metric one of 8 (its G1 G2 G3 bits)
    int32_t m_a[16], m_b[16];
    int32_t *pm = m_a, *nm = m_b;
    for (int st = 0; st < 16; st++) {
        pm[st] = (st == 0) ? 0 : -1000000;
    }
    int at = 102;
    for (int step = 0; step < STEPS; step++) {
        int32_t v0 = s3[at], v1 = 0, v2 = 0;
        if (step < C1_BITS) {
            if ((step & 1) == 0) {
                v1 = s3[at + 1];
                at += 2;
            } else {
                at += 1;
            }
        } else {
            v1 = s3[at + 1];
            if (((step - C1_BITS) & 3) == 0) {
                v2 = s3[at + 2];
                at += 3;
            } else {
                at += 2;
            }
        }
        // butterflies: states s and s + 8 both go to 2 s (input 0) and 2 s + 1 (input 1); G1, G2 and G3 all have D^0
        // and D^4, so the other three branches' outputs are the first's inverted: its metric negated
        uint16_t dec = 0;
        for (int s0 = 0; s0 < 8; s0++) {
            uint8_t o = MOTHER_OUT[s0][0];
            int32_t x = ((o & 1) ? v0 : -v0) + ((o & 2) ? v1 : -v1) + ((o & 4) ? v2 : -v2);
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
        tch_paths[step] = dec;
        int32_t *t = pm;
        pm = nm;
        nm = t;
    }
    uint8_t c[STEPS];
    int s = 0;
    for (int step = STEPS - 1; step >= 0; step--) {
        c[step] = (uint8_t)(s & 1);
        int hi = (tch_paths[step] >> s) & 1;
        s = (s >> 1) | (hi << 3);
    }
    for (int i = 0; i < 56; i++) {
        frame_a[CLASS1[i] - 1] = c[2 * i];
        frame_b[CLASS1[i] - 1] = c[2 * i + 1];
    }
    const uint8_t *c2 = &c[C1_BITS];
    for (int i = 0; i < 30; i++) {
        frame_a[CLASS2[i] - 1] = c2[2 * i];
        frame_b[CLASS2[i] - 1] = c2[2 * i + 1];
    }
    uint8_t f[8];
    crc8(c2, 60, f);
    return memcmp(f, &c2[60], 8) == 0;
}
