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

#ifndef DM32_TONE_CONTROL_H
#define DM32_TONE_CONTROL_H

#include <stdbool.h>
#include <stdint.h>

// Bass and treble for the received voice (settings.tone_controls: the bass in bits 3:0, the treble in 7:4, each a
// step of 2 dB, -3 .. +3, 0 flat, as sign and size: bit 3 the minus, bits 2:0 the size; 0xFF, the byte's old
// padding, is out of range and reset to 0 by settings_load()). Shelving filters on the voice the CPU plays (voice_play.c, dmr_sound.c),
// before the Rx AGC. FM goes through the CPU for them while one is set (#580: the baseband path of the APRS channels,
// aprs_radio.c, radio_rx.c aprs_rx_update()); both 0: no filter, FM straight from the FM chip as before.
#define TONE_STEP_MAX 3

typedef struct {
    int32_t x1[2], x2[2], y1[2], y2[2]; // the bass's, the treble's
} tone_control_t;

int tone_control_step(bool treble);                            // -3 .. +3
void tone_control_set_step(bool treble, int step);             // clamped
void tone_control_reset(tone_control_t *t);                    // a new call
int32_t tone_control_sample(tone_control_t *t, int32_t s);     // one sample, saturated to 16 bits
void tone_control_block(tone_control_t *t, int16_t *x, int n); // in place
bool tone_control_on(void);                                    // bass or treble set

#endif
