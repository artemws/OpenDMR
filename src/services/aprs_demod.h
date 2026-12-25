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

// AFSK 1200 (Bell 202) AX.25 frames from the FM discriminator at 8 kHz (the HR_C7000's recording, as the other
// software receivers): mark 1200 Hz, space 2200 Hz; NRZI, HDLC flags, bit stuffing, FCS CRC-16/X.25. No OS, no
// hardware, all integer; also built on the PC (tools/aprs/c). Model: tools/aprs/afsk_demod.py (the same steps, but its
// bit clock has no rate tracking: the sender's bit rate a few % off is followed here only).
#ifndef APRS_DEMOD_H
#define APRS_DEMOD_H

#include <stdbool.h>
#include <stdint.h>

#define APRS_DEMOD_SLICERS  5
#define APRS_DEMOD_FRAME_MAX 332 // an AX.25 UI frame: 10 addresses, control, PID, 256 bytes, FCS (+ room)
#define APRS_DEMOD_WINDOW   7    // one bit at 8 kHz

// A frame whose FCS was right, without the FCS: the addresses first
typedef void (*aprs_demod_cb)(void *ctx, const uint8_t *frame, int length);

// One slicer: the mark energy against the space energy times its own gain (the transmitter's pre-emphasis and the
// receiver's filters tilt the two tones), a bit clock on its decisions, its own HDLC.
typedef struct {
    uint32_t phase;     // the bit clock: 2^32 a bit, tone changes pulled to 0, the bit read at 2^31
    int32_t step;       // the bit clock's rate against 1200 Bd: the sender's own (a few % off), learnt on the changes
    bool sign;          // the last decision (mark)
    bool tone;          // the tone read at the last bit's middle
    uint8_t ones;       // 1s in a row
    bool in_frame;      // a flag seen
    uint16_t bits;      // the frame's bits so far (unstuffed)
    uint8_t frame[APRS_DEMOD_FRAME_MAX + 2];
} aprs_slicer;

typedef struct {
    int32_t dc;         // the input's running mean, Q8
    uint8_t mark_i, space_i; // the mixers' table positions
    uint8_t w;          // the window's position
    int16_t prod[4][APRS_DEMOD_WINDOW]; // mark I Q, space I Q products in the window
    int32_t sum[4];
    aprs_slicer s[APRS_DEMOD_SLICERS];
    uint32_t n;         // samples so far
    uint32_t last_n;    // the last frame given: its end, its FCS (the other slicers' copies dropped)
    uint16_t last_fcs;
    aprs_demod_cb cb;
    void *ctx;
    uint32_t frames, crc_errors; // counters
} aprs_demod;

void aprs_demod_init(aprs_demod *d, aprs_demod_cb cb, void *ctx);
void aprs_demod_samples(aprs_demod *d, const int16_t *x, int count);

#endif
