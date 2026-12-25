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

// SSTV images from the FM discriminator at 8 kHz (#662): the VIS header picks the mode (sstv_modes.h), each frame's
// sync times it, each pixel is the tone's mean over its time, at the mode's own width. The frames come out as records
// (sstv_modes.h), as the image is kept in the flash. No OS, no hardware, all integer; also built on the PC
// (tools/sstv/c, checked by tools/sstv/sstv_c_check.py).
#ifndef SSTV_DEMOD_H
#define SSTV_DEMOD_H

#include <stdbool.h>
#include <stdint.h>

#include "sstv_modes.h"

#define SSTV_RING  1024 // the tone kept (samples): a sync searched, the pixels behind the newest
#define SSTV_TICKS 600  // the tone's 1 ms means kept: the VIS header (0.91 s) and its leader
#define SSTV_FIR   31   // the complex low pass's taps

// A mode's VIS header heard: the image starts
typedef void (*sstv_start_cb)(void *ctx, sstv_mode mode, int16_t offset_hz);
// A frame read: its record (sstv_modes.h, m->record bytes)
typedef void (*sstv_frame_cb)(void *ctx, int frame, const uint8_t *record);
// The image ended: all its frames given (complete), else lost or a new header
typedef void (*sstv_end_cb)(void *ctx, bool complete);

typedef struct {
    uint8_t kind;  // SSTV_PART_x
    uint8_t scan;
    uint16_t width;
    uint16_t at_byte; // SSTV_PART_SCAN: where in the record
    int32_t at;    // from the frame's start, Q16 samples
    int32_t len;
} sstv_item;

typedef struct {
    // the front end: the tone's frequency each sample
    uint8_t nco;                    // the mixer's table position (1700 Hz: 17 cycles in 80 samples)
    uint8_t fir_at;
    int16_t fir_i[SSTV_FIR], fir_q[SSTV_FIR];
    int32_t last_i, last_q;
    uint32_t n;                     // tone samples so far (the index of the next one)
    int16_t tone[SSTV_RING];        // Hz
    // the VIS header: 1 ms means
    int32_t tick_sum;
    uint8_t tick_fill;
    uint32_t ticks_n;
    int16_t ticks[SSTV_TICKS];
    bool vis_seen;                  // a header matched: the best of the next few ticks taken
    uint8_t vis_left;
    uint8_t vis_mode;
    int32_t vis_err;
    int32_t vis_offset;
    uint32_t vis_end;               // its stop bit's end, tone samples
    bool vis_any;
    uint32_t vis_last;              // the last header taken: its end
    // the image
    bool active;
    sstv_mode mode;
    const sstv_mode_info *info;
    int16_t offset;                 // the tone's offset (Hz): the header's leader, then the syncs
    int frames;
    int64_t period;                 // a frame (sync to sync), Q16 samples, as the mode has it
    int64_t base;                   // frame 0's sync end as the header has it (absolute tone samples, Q16)
    int64_t resid;                  // the last good sync's end from where the period has it (Q16)
    int items;
    sstv_item item[SSTV_PARTS_MAX];
    int sync_item;
    int frame;                      // the frame being read ...
    int item_at;                    // ... its item ...
    int col;                        // ... and column
    int64_t frame_start;            // its start, Q16
    // the syncs: a line fitted to (frame, sync end) of the good ones
    int good;
    int64_t sk, skk, sm, skm;       // sums: k, k^2, m, k m (m: the sync's end from where the period has it, Q4)
    int misses;                     // syncs in a row not found
    uint8_t record[SSTV_RECORD_MAX];
    // what the UI shows
    uint8_t sync_quality;           // the last 16 syncs: 0..100 (% found)
    uint32_t sync_hist;
    sstv_start_cb on_start;
    sstv_frame_cb on_frame;
    sstv_end_cb on_end;
    void *ctx;
} sstv_demod;

void sstv_demod_init(sstv_demod *d, sstv_start_cb on_start, sstv_frame_cb on_frame, sstv_end_cb on_end, void *ctx);
void sstv_demod_samples(sstv_demod *d, const int16_t *x, int count);
void sstv_demod_stop(sstv_demod *d); // the image (if any) ended now, the header looked for again

#endif
