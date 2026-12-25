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

// The TETRA speech traffic channel and speech decoder (#669), from ETSI EN 300 395-2 V1.3.1 (clause numbers are its):
// a full slot's 432 bits (TCH/S, clause 5.5) to its two speech frames of 137 bits, and a speech frame (the ACELP
// codec, clause 4) to 240 samples at 8 kHz. All integer (the radio's CPU has no FPU); no OS, no hardware: also built
// on the PC (tetra/c). Our own code; the codebooks' numbers are the standard's (tetra_codebooks.c).
#ifndef TETRA_CODEC_H
#define TETRA_CODEC_H

#include <stdbool.h>
#include <stdint.h>

#define TETRA_SPEECH_BITS    137 // a speech frame: 30 ms
#define TETRA_SPEECH_SAMPLES 240 // 8 kHz

// The decoder's state from one frame to the next (tetra_acelp_init())
typedef struct {
    int16_t lsp_old[10];        // the last frame's LSPs (cosine domain, Q15)
    int16_t old_exc[143 + 15 + TETRA_SPEECH_SAMPLES]; // the excitation: the past (the longest pitch lag and the
                                                      // interpolation filter's half) and this frame
    int16_t mem_syn[10];        // the synthesis filter's memory
    int16_t last_ener_pit;      // the gains' prediction: the last pitch and code energies (log2 Q8)
    int16_t last_ener_cod;
    int16_t old_t0;             // the last pitch lag (a bad frame's)
    int16_t old_prm[23];        // the last good frame's parameters (a bad frame repeats them)
} tetra_acelp_t;

void tetra_acelp_init(tetra_acelp_t *d);
// A speech frame (bits[0] is B1) to 240 samples; bad: the frame lost (its CRC wrong, or stolen): concealed (4.2.3.2)
void tetra_acelp_decode(tetra_acelp_t *d, const uint8_t bits[TETRA_SPEECH_BITS], bool bad,
                        int16_t out[TETRA_SPEECH_SAMPLES]);

// A full slot TCH/S: its 432 type-4 bits as soft values (descrambled; positive: 1, as tetra_phy.c's) to the two
// speech frames A and B (B1 first); true: the CRC of the most sensitive bits (class 2) right
bool tetra_tch_decode(const int8_t soft4[432], uint8_t frame_a[TETRA_SPEECH_BITS],
                      uint8_t frame_b[TETRA_SPEECH_BITS]);

// the standard's codebooks (tetra_codebooks.c)
extern const int16_t tetra_lsp_cb1[256 * 3];
extern const int16_t tetra_lsp_cb2[512 * 3];
extern const int16_t tetra_lsp_cb3[512 * 4];
extern const int16_t tetra_gain_cb[64 * 2];

#endif
