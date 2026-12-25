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

// SSTV audio from an image's records (#662): the VIS header, the mode's lead, then each frame's parts
// (sstv_modes.h) as a phase continuous sine at 8 kHz, timed to the fraction of a sample (no drift over minutes). One
// sample at a time, from an interrupt: the frames' records come from a double buffer the caller fills ahead
// (sstv_txgen_wanted()). No OS, no hardware; also built on the PC (tools/sstv/c).
#ifndef SSTV_TXGEN_H
#define SSTV_TXGEN_H

#include <stdbool.h>
#include <stdint.h>

#include "sstv_modes.h"

typedef struct {
    const sstv_mode_info *m;
    int16_t amplitude;
    uint32_t phase;      // the sine's, 2^32 a cycle
    uint32_t n;          // samples given
    int64_t part_end;    // the part playing: its end (Q16 samples from the start) ...
    int64_t part_start;
    int part;            // ... its index: the header's (0 .. SSTV_VIS_PARTS - 1), the lead, then the frames'
    int frame;           // -1: the header and the lead
    int frames;
    bool done;
    sstv_part vis[SSTV_VIS_PARTS];
    // the records: frame k in rec[k & 1], ready[k & 1] == k + 1 once loaded
    uint8_t rec[2][SSTV_RECORD_MAX];
    volatile int ready[2];
    volatile uint32_t late; // frames started before their record was in (grey sent)
} sstv_txgen;

void sstv_txgen_init(sstv_txgen *g, sstv_mode mode, int16_t amplitude);
int16_t sstv_txgen_sample(sstv_txgen *g); // the next sample (0 once done)
bool sstv_txgen_done(const sstv_txgen *g);
// The frame whose record the generator wants loaded next (into rec[k & 1], then ready[k & 1] = k + 1); -1: none
int sstv_txgen_wanted(const sstv_txgen *g);
uint32_t sstv_txgen_progress(const sstv_txgen *g); // frames sent

#endif
