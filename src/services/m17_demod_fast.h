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
// M17 4FSK demodulation from the recording at 19.2 kHz (p25_phy.c AFREC_19K2: the discriminator at 38.4 kHz, two
// samples in a row averaged: 4 samples a symbol, a frame 768): no OS, no hardware; also built on the PC. A fixed
// equaliser first (9 taps).
// The syncs by correlation (each start's, once). Hunting: the starts whose sync is there a frame later too, the best
// few decoded, one whose LICH decodes or whose LSF's CRC is good taken. Locked: the timing to a fraction of a sample
// (smoothed); a lock verified (an LSF's CRC, two LICHs in a row) or not (maybe noise's: a miss ends it, the LSF-like
// starts in its frames decoded and one with a good CRC taken over). Per frame the 4 levels decision directed and a
// 3-tap equaliser fitted to the decisions. Soft symbols out as m17_demod.h's (the level x M17_SOFT_ONE).
#ifndef M17_DEMOD_FAST_H
#define M17_DEMOD_FAST_H

#include <stdbool.h>
#include <stdint.h>
#include "m17_demod.h" // m17_demod_cb, M17_DEMOD_LOST

#define M17_FAST_RING  2048 // samples kept (107 ms; a frame is 768, hunting looks at two)
#define M17_FAST_FRAME 768
#define M17_FAST_TAPS  9
#define M17_FAST_LSF_CANDS 3

typedef struct {
    int16_t h[2 * M17_FAST_TAPS]; // the equaliser's input (the last ones, twice over)
    int hi;                    // ... the next written
    int16_t x[M17_FAST_RING];  // the samples (equalised)
    int16_t c[M17_FAST_RING];  // each start's stream sync correlation (Q12, negative: the LSF's; 0: not computed in full)
    int16_t score[M17_FAST_FRAME]; // hunting: the correlations at m and a frame on, summed
    uint32_t w;                // samples in (free running)
    uint32_t signs;            // the last 32 samples' signs against dc (the newest bit 0)
    int32_t dc;                // the samples' slow mean (Q8)
    uint32_t cn;               // the starts whose correlation is known: up to here
    uint32_t n;                // hunting: from here
    bool locked;
    int64_t t;                 // locked: the frame's start, samples Q8
    bool verified;             // locked: by an LSF's CRC or two LICHs in a row (else its syncs maybe noise's)
    int misses, rivals;        // locked: frames in a row without the sync, with a better one elsewhere
    int lich_good, lich_bad;   // locked: stream frames in a row whose LICH decodes, does not
    unsigned allow;            // locked: the syncs the next frame can start with (1 << kind each)
    int lsf_n;                 // unverified: LSF-like starts seen elsewhere, their CRC checked once their frames are in
    uint32_t lsf_at[M17_FAST_LSF_CANDS]; // ... where (in time order)
    uint32_t lock_m;           // the lock's first frame (hunting again from there)
    bool have_cen;
    int32_t cen[4];            // the 4 levels carried over frames (samples Q8)
    bool excluded_set;
    uint32_t excluded;         // a lock the LICH sent hunting: left out of the next hunt
    m17_demod_cb cb;
    void *ctx;
    uint32_t syncs, moves, lost, lich_drops, eots, hunts; // counters
    int32_t g;                 // the last frame's level step (samples Q8: +3 is cen[3])
} m17_fast;

void m17_fast_init(m17_fast *d, m17_demod_cb cb, void *ctx);
void m17_fast_samples(m17_fast *d, const int16_t *x, int count);

#endif
