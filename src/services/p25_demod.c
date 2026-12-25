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
 * OpenDMR, service: P25 Phase 1 C4FM demodulation (p25_demod.h) from the FM discriminator at 19.2 kHz, as worked out
 * first at 8 kHz on the radio's recordings (p25_soft/py demod.py: our transmitter's test frames, 0 symbols wrong of
 * 6912 with a strong signal).
 *
 * - the samples through DMR's receive filter (fsk4_rrc_4800, root raised cosine 0.2) into fsk4.c's ring; a symbol every
 *   4 samples, read by cubic interpolation.
 * - hunting: every half sample (an eighth of a symbol), the frame sync's 24 symbols (0x5575F5FF77FF, both
 *   polarities) first by their signs at their samples (fsk4_sign_window()), then a least squares fit of gain and DC; the best of those
 *   close together, refined to an eighth of a sample, starts the time line at its first symbol.
 * - locked: each symbol from the time line, scaled by the gain and DC, through the levels' running means (DMR's
 *   relevel, symbol by symbol: the thresholds evenly spaced between the outer two) and the 3-tap equaliser (one symbol
 *   late, its middle tap the mode's), decided, out: on weak recordings 1037 symbols wrong of 35000 to 436
 *   (p25_soft/py/check.py weak1 .. weak5). The thresholds from all four means (as fsk4_relevel()) were 476 there, and
 *   on YSF through the 12.5 kHz filter they ran away: a squeezed -3 (after a +3) taken as a -1 pulled the -1 mean out,
 *   the -3/-1 threshold with it, more -3s taken as -1s; 45 of 55 room command slices wrong in a call, an
 *   ideal demodulator none on the same recording (2026-11-29). The last 24 dibits out the sync (2 wrong at most): it
 *   fitted again within 0.6 of a symbol of where it is (the timing, gain and DC from it; a sync still when the fit
 *   is not good enough, the time line kept). No sync for LOST_SYMS: lost. The hunt goes on while locked once no sync came for HUNT_SYMS (another transmitter, its timing).
 */

#include <string.h>

#include "p25_demod.h"

#define Q          FSK4_Q
#define ONE        FSK4_ONE
#define HUNT_STEP  (ONE / 2)         // hunting: a start every half sample (the signs: the sample at or before it)
#define REFINE     (ONE / 8)         // ... the best refined in eighths of a sample (+-2 of them)
#define APART      (5 * ONE)         // hunting: candidates further apart than this are different syncs
#define FINE_STEP  1638              // a tenth of a symbol (0.4 sample), Q12
#define TRACK      6                 // a sync refined within +-TRACK tenths of a symbol
#define G_MIN      (80 << 8)         // gain at least (Q8 a level)
#define HUNT_ERR   154               // the fit's mean squared error under 0.6 level^2 (Q8) hunting ...
#define TRACK_ERR  200               // ... 0.78 where the dibits say a sync is
#define SYNC_WRONG 2                 // dibits of the sync wrong at most, locked
#define HUNT_SYMS  900               // locked without a sync this long: hunting too (longer than an LDU, 864)
#define LOST_SYMS  2000              // ... and lost
#define REBASE_AT  (1U << 18)        // samples: the Q12 times kept within int32
#define REBASE_BY  (1U << 17)        // a multiple of the ring
#define LEVEL_RATE 5                 // the levels' running means: 1/32 of each symbol

// P25's frame sync: 24 dibits; hunting, of their signs at least 21 right (or at most 3: the other polarity)
static const p25_demod_sync P25_SYNC = {0x5575F5FF77FFULL, 24, 21, 243};

static int8_t level_of(unsigned dibit)
{
    static const int8_t lv[4] = {1, 3, -1, -3}; // 00 +1, 01 +3, 10 -1, 11 -3
    return lv[dibit & 3];
}

static void make_pattern(p25_demod *d)
{
    int n = d->sync->n;
    for (int k = 0; k < n; k++) {
        d->pattern[k] = level_of((unsigned)(d->sync->word >> (2 * (n - 1 - k))));
    }
    d->sign_mask = (1ULL << n) - 1;
    for (int k = 0; k < n; k++) {
        if (d->pattern[k] > 0) {
            d->sign_positive |= 1ULL << k;
        }
    }
}

static int32_t sym_t(int32_t t, int k)
{
    return fsk4_sym_t(t, k, FSK4_SPS_4800_NUM, FSK4_SPS_DEN);
}

void p25_demod_init(p25_demod *d, p25_demod_cb cb, void *ctx)
{
    p25_demod_init_sync(d, cb, ctx, &P25_SYNC);
}

void p25_demod_init_sync(p25_demod *d, p25_demod_cb cb, void *ctx, const p25_demod_sync *sync)
{
    memset(d, 0, sizeof(*d));
    d->sync = sync;
    make_pattern(d);
    fsk4_fir_init(&d->rrc, fsk4_rrc_4800, d->hist, FSK4_RRC_TAPS, 12);
    for (int i = 0; i < 4; i++) {
        d->m[i] = (2 * i - 3) * 256;
    }
    fsk4_ring_init(&d->x, d->buf, P25_DEMOD_RING);
    d->cb = cb;
    d->ctx = ctx;
    d->hunt_t = 20 << Q;
    d->sign = 1;
}

// the sync at t (its first symbol) fitted with sign; true: under max
static bool fit_sync(const p25_demod *d, int32_t t, int sign, int32_t max, fsk4_fit_t *f)
{
    int32_t v[24];
    int8_t p[24];
    int n = d->sync->n;
    for (int k = 0; k < n; k++) {
        v[k] = fsk4_at(&d->x, sym_t(t, k));
        p[k] = (int8_t)(sign * d->pattern[k]);
    }
    return fsk4_fit(v, p, n, G_MIN, max, f);
}

static int32_t oldest_t(const p25_demod *d)
{
    return (d->x.n > P25_DEMOD_RING - 16) ? (int32_t)((d->x.n - P25_DEMOD_RING + 16) << Q) : 0;
}

// symbol k in levels Q8 (+3: 768) from the time line, gain and DC; then through the levels' running means (as
// fsk4_relevel(), symbol by symbol: the FM's non-linearity and what the fit's DC missed), the means updated. The
// thresholds come from the outer means only, evenly spaced: the inner means take the squeezed outer symbols that cross
// the fixed boundaries, and thresholds from them follow those (the file's head)
static int32_t symbol(p25_demod *d, int k)
{
    int32_t gs = (d->g >> 8) ? (d->g >> 8) : 1;
    int32_t v = d->sign * (fsk4_at(&d->x, sym_t(d->t, k)) - d->dc) * 256 / gs;
    int32_t *m = d->m;
    int i = (v >= 512) ? 3 : (v >= 0) ? 2 : (v >= -512) ? 1 : 0;
    m[i] += (v - m[i]) >> LEVEL_RATE;
    int32_t step = (m[3] - m[0]) / 6; // a level
    int32_t tn = m[0] + step, t0 = (m[0] + m[3]) / 2, tp = m[3] - step;
    if (v >= tp) {
        return 512 + (v - tp) * 256 / ((m[3] - tp > 1) ? (m[3] - tp) : 1);
    }
    if (v >= t0) {
        return 512 * (v - t0) / ((tp - t0 > 1) ? (tp - t0) : 1);
    }
    if (v >= tn) {
        return -512 * (t0 - v) / ((t0 - tn > 1) ? (t0 - tn) : 1);
    }
    return -512 - (tn - v) * 256 / ((tn - m[0] > 1) ? (tn - m[0]) : 1);
}

// symbol out next: out (its neighbours read again, the equaliser's)
static void restart(p25_demod *d, int out)
{
    d->z2 = symbol(d, out - 1);
    d->z1 = symbol(d, out);
    d->k = out + 1;
}

// a time line from a sync starting at t. Locked already: the dibits go on from where they are (none twice, none
// skipped: the receiver needs them in a row), on the new line
static void lock_at(p25_demod *d, int32_t t, int sign, const fsk4_fit_t *f)
{
    int out = 0;
    if (d->locked) {
        d->relocks++;
        int64_t ahead = (int64_t)t - sym_t(d->t, d->k - 1); // the sync's start from the next symbol due out, Q12
        out = -(int)((ahead * FSK4_SPS_DEN + (ahead >= 0 ? FSK4_SPS_4800_NUM / 2 : -FSK4_SPS_4800_NUM / 2)) /
                     FSK4_SPS_4800_NUM);
    }
    d->locked = true;
    d->t = t;
    d->sign = sign;
    d->g = f->g;
    d->dc = f->dc;
    d->since_sync = 0;
    d->syncs++;
    restart(d, out);
}

// hunting (not locked, or locked without a sync for HUNT_SYMS): the candidates whose symbols are all in
static void hunt(p25_demod *d)
{
    int n = d->sync->n, hunt_signs = d->sync->hunt_signs;
    while (fsk4_have(&d->x, sym_t(d->hunt_t, n) + FINE_STEP)) {
        if (d->locked && (d->since_sync < HUNT_SYMS)) {
            d->cand = false;
            d->hunt_t = sym_t(d->t, d->k); // kept up with the time line
            return;
        }
        int32_t t = d->hunt_t;
        uint32_t i0 = (uint32_t)(t >> Q);
        d->hunt_t = t + HUNT_STEP;
        uint64_t win = fsk4_sign_window(d->signs, P25_DEMOD_RING, i0) & d->sign_mask;
        int same = n - __builtin_popcountll(win ^ d->sign_positive);
        int sign = (same >= hunt_signs) ? 1 : (same <= n - hunt_signs) ? -1 : 0;
        fsk4_fit_t f;
        if (sign && fit_sync(d, t, sign, HUNT_ERR, &f) && (!d->cand || (f.err < d->cand_fit.err))) {
            d->cand = true;
            d->cand_t = t;
            d->cand_sign = sign;
            d->cand_fit = f;
        }
        if (d->cand && ((t - d->cand_t) > APART)) { // the best of those close together, refined
            int32_t c = d->cand_t;
            for (int s = -2; s <= 2; s++) {
                fsk4_fit_t g;
                if (s && fit_sync(d, c + s * REFINE, d->cand_sign, d->cand_fit.err, &g)) {
                    d->cand_t = c + s * REFINE;
                    d->cand_fit = g;
                }
            }
            d->cand = false;
            lock_at(d, d->cand_t, d->cand_sign, &d->cand_fit);
        }
    }
}

static unsigned decide(int32_t z) // z: Q8 levels
{
    return (z >= 512) ? 1 : (z >= 0) ? 0 : (z >= -512) ? 2 : 3;
}

// locked: the symbols whose samples are in, out
static void track(p25_demod *d)
{
    while (d->locked && fsk4_have(&d->x, sym_t(d->t, d->k + 1) + TRACK * FINE_STEP)) {
        int32_t z0 = symbol(d, d->k);
        unsigned db = decide((d->sync->eq_center * d->z1 - 13 * (d->z2 + z0)) >> 8); // symbol k - 1, equalised
        d->z2 = d->z1;
        d->z1 = z0;
        d->k++;
        d->since_sync++;
        d->symbols++;
        d->last = (d->last << 2) | db;
        d->cb(d->ctx, (int)db);
        // the sync just out (its last symbol k - 2): its place and the levels again from it; the dibits right but the
        // fit not good enough (weak): a sync still, the time line and levels kept
        int n = d->sync->n;
        uint64_t diff = (d->last ^ d->sync->word) & ((1ULL << (2 * n)) - 1);
        int wrong = 0;
        for (int i = 0; (i < n) && (wrong <= SYNC_WRONG); i++) {
            wrong += ((diff >> (2 * i)) & 3) != 0;
        }
        if ((wrong <= SYNC_WRONG) && (d->since_sync >= n)) {
            int32_t due = sym_t(d->t, d->k - 1 - n), best_t = 0, best_err = TRACK_ERR;
            fsk4_fit_t best = {0, 0, 0};
            for (int s = -TRACK; s <= TRACK; s++) {
                fsk4_fit_t f;
                if (fit_sync(d, due + s * FINE_STEP, d->sign, best_err, &f)) {
                    best_err = f.err;
                    best = f;
                    best_t = due + s * FINE_STEP;
                }
            }
            if (best_err < TRACK_ERR) {
                d->t = best_t;
                d->g = best.g;
                d->dc = best.dc;
                restart(d, n);
            }
            d->since_sync = 0;
            d->syncs++;
        }
        if (d->since_sync >= LOST_SYMS) {
            d->locked = false;
            d->lost++;
            d->hunt_t = sym_t(d->t, d->k);
            d->cb(d->ctx, P25_DEMOD_LOST);
        }
    }
}

// a filtered sample in
static void put(p25_demod *d, int32_t s)
{
    fsk4_sign_put(d->signs, P25_DEMOD_RING, d->x.n, s > (d->dc_slow >> 8));
    fsk4_put(&d->x, s);
    d->dc_slow += ((s << 8) - d->dc_slow) >> 11;
}

// after the samples in: hunting, tracking
static void run(p25_demod *d)
{
    int32_t oldest = oldest_t(d);
    if (d->hunt_t < oldest) {
        d->hunt_t = oldest;
        d->cand = false;
    }
    if (d->locked && (sym_t(d->t, d->k) < oldest)) { // fell behind (the task late): hunting again
        d->locked = false;
        d->lost++;
        d->hunt_t = oldest;
        d->cb(d->ctx, P25_DEMOD_LOST);
    }
    hunt(d);
    track(d);
    hunt(d); // after a loss, or once no sync came for a while
    if (d->x.n >= REBASE_AT) {
        fsk4_rebase(&d->x, REBASE_BY);
        int32_t by = (int32_t)(REBASE_BY << Q);
        d->hunt_t -= by;
        d->t -= by;
        d->cand_t -= by;
    }
}

void p25_demod_samples(p25_demod *d, const int16_t *x, int count)
{
    for (int k = 0; k < count; k++) {
        put(d, fsk4_clip16(fsk4_fir_step(&d->rrc, x[k])));
    }
    run(d);
}

void p25_demod_filtered(p25_demod *d, const int16_t *y, int count)
{
    for (int k = 0; k < count; k++) {
        put(d, y[k]);
    }
    run(d);
}
