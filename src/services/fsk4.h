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

// 4FSK from the FM discriminator recording at 19.2 kHz (p25_phy.c AFREC_19K2), the parts the software receivers share
// (DMR, P25, YSF, NXDN): the samples kept in a ring and read at any time by cubic interpolation, an input FIR, a least
// squares fit of gain and DC to known symbols (a sync word), soft symbols. No OS, no hardware, all integer; also built
// on the PC.
#ifndef FSK4_H
#define FSK4_H

#include <stdbool.h>
#include <stdint.h>

// Times are in samples Q12 (int32: the receivers move them back before 2^19 samples)
#define FSK4_Q   12
#define FSK4_ONE (1 << FSK4_Q)
#define FSK4_FS   19200
// 4800 symbols/s (DMR, P25, YSF, NXDN96): a symbol every 4 samples; 2400 (NXDN48) 8
#define FSK4_SPS_4800_NUM (4 * FSK4_ONE) // symbol k of a frame at t: t + (k * NUM + DEN / 2) / DEN
#define FSK4_SPS_DEN      1

// the samples: ring[n % size] sample n (size a power of two), 16 bits (put clips)
typedef struct {
    int16_t *x;
    uint32_t mask; // size - 1
    uint32_t n;    // samples in so far
} fsk4_ring;

void fsk4_ring_init(fsk4_ring *r, int16_t *buf, uint32_t size);
static inline int16_t fsk4_clip16(int32_t v)
{
    return (int16_t)((v > 32767) ? 32767 : ((v < -32767) ? -32767 : v));
}
static inline void fsk4_put(fsk4_ring *r, int32_t v)
{
    r->x[r->n & r->mask] = fsk4_clip16(v);
    r->n++;
}
// the signal at time t (Q12), cubic (Catmull-Rom); needs the samples t - 1 .. t + 2
int32_t fsk4_at(const fsk4_ring *r, int32_t t);
// t can be read (its samples in)
static inline bool fsk4_have(const fsk4_ring *r, int32_t t)
{
    return ((t >> FSK4_Q) + 3) <= (int32_t)r->n;
}
// the time of symbol k (0 .. 1000) of a frame starting at t, the symbol period num / den samples (32-bit: the CPU
// has no 64-bit divide)
static inline int32_t fsk4_sym_t(int32_t t, int k, int32_t num, int32_t den)
{
    return t + (k * num + den / 2) / den;
}
// the samples moved back by `by` (a multiple of the ring's size): n reduced, the caller's times by by << FSK4_Q
void fsk4_rebase(fsk4_ring *r, uint32_t by);

// Each sample's sign (against a slow mean) for hunting a sync: kept by phase (n % 4: a symbol every 4 samples), so
// that the 24 symbols of a sync starting at sample i are 24 bits in a row of one phase. words: size / 32 (size the
// ring's, a multiple of 128)
static inline void fsk4_sign_put(uint32_t *words, uint32_t size, uint32_t n, bool positive)
{
    uint32_t b = ((n & 3) * (size / 4)) + ((n >> 2) & (size / 4 - 1));
    if (positive) {
        words[b >> 5] |= 1U << (b & 31);
    } else {
        words[b >> 5] &= ~(1U << (b & 31));
    }
}
// the signs of samples i, i + 4, i + 8 ... (64 of them, bit k: sample i + 4 k)
uint64_t fsk4_sign_window(const uint32_t *words, uint32_t size, uint32_t i);

// A symmetric FIR on the input (n odd; taps[0 .. n / 2] given, Q(shift)): the history in hist (2 n: kept twice, no
// wrapping in the sums), the input clipped to 16 bits
#define FSK4_RRC_TAPS 49 // the receive filter at 4800 symbols/s (DMR, P25, YSF, NXDN96): root raised cosine, alpha 0.2,
                         // +-6 symbols
extern const int16_t fsk4_rrc_4800[FSK4_RRC_TAPS / 2 + 1]; // Q12, sum 4096
typedef struct {
    const int16_t *taps;
    int16_t *hist;
    int n, pos, shift;
} fsk4_fir;
void fsk4_fir_init(fsk4_fir *f, const int16_t *taps, int16_t *hist, int n, int shift);
int32_t fsk4_fir_step(fsk4_fir *f, int32_t x);

// Gain and DC by least squares of the values v to the symbols p (levels +-1, +-3), n of them: v ~ g p + dc. The gain
// Q8 (per symbol level), the error the mean squared residual in levels^2, Q8. False (the others not set): the gain under
// g_min or the error not under err_max
typedef struct {
    int32_t g, dc, err;
} fsk4_fit_t;
bool fsk4_fit(const int32_t *v, const int8_t *p, int n, int32_t g_min, int32_t err_max, fsk4_fit_t *out);

// A value as a soft symbol: (v - dc) / gain x one (gain Q8 a level), clipped to +-127
int fsk4_soft(int32_t v, int32_t g, int32_t dc, int one);

// A block's symbols in levels Q8 (+3: 768): the four levels' means from the decisions (thresholds 0, +-512), the
// thresholds put at their midpoints, mapped back to 0 and +-512, piecewise linear (the FM's non-linearity, DC)
void fsk4_relevel(int32_t *z, int n);
// The same block through the 3-tap equaliser (-0.05, 0.95, -0.05: least squares on DMR's 8 kHz recordings, the
// intersymbol interference of the old 3.3 kHz low-pass); its first and last symbols as they are
void fsk4_eq3(int32_t *z, int n);

#endif
