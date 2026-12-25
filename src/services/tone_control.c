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
 * OpenDMR: bass and treble for the received voice (tone_control.h).
 */

#include "hw.h"
#include "settings.h"
#include "tone_control.h"

#define TONE_STEPS 6     // -6, -4, -2, +2, +4, +6 dB (0: no filter)
#define COEF_SHIFT 12    // the coefficients in 1 / 4096
#define STATE_MAX  65535 // the outputs kept for the feedback: the sums stay in 32 bits (|sum| < 2^30)

// RBJ shelving filters (S = 1) at 8 kHz: the bass a low shelf at 400 Hz, the treble a high shelf at 2 kHz;
// b0, b1, b2, a1, a2 (a0 = 1). Response checked: +-6 dB at 100 Hz / 3.9 kHz, within 0.2 dB at 1 kHz
static const int16_t BASS[TONE_STEPS][5] = {
    {3796, -6182, 2610, -6071, 2421}, // -6 dB
    {3894, -6258, 2619, -6184, 2491}, // -4 dB
    {3994, -6329, 2625, -6292, 2560}, // -2 dB
    {4201, -6453, 2626, -6491, 2692}, // +2 dB
    {4309, -6505, 2621, -6583, 2755}, // +4 dB
    {4420, -6551, 2612, -6671, 2816}, // +6 dB
};
static const int16_t TREBLE[TONE_STEPS][5] = {
    {2900, 584, 518, -826, 732},   // -6 dB
    {3254, 438, 569, -552, 716},   // -4 dB
    {3651, 246, 629, -276, 706},   // -2 dB
    {4596, -310, 792, 276, 706},   // +2 dB
    {5157, -694, 901, 552, 716},   // +4 dB
    {5786, -1166, 1034, 826, 732}, // +6 dB
};

// A setting's nibble: signed 4 bits, -3 .. +3 steps of 2 dB; else none
static const int16_t *coefs(const int16_t table[TONE_STEPS][5], int step)
{
    if ((step == 0) || (step < -TONE_STEP_MAX) || (step > TONE_STEP_MAX)) {
        return 0;
    }
    return table[(step < 0) ? (step + TONE_STEP_MAX) : (step + TONE_STEP_MAX - 1)];
}

int tone_control_step(bool treble)
{
    int nibble = (settings.tone_controls >> (treble ? 4 : 0)) & 0x0F;

    return (nibble & 0x08) ? -(nibble & 0x07) : nibble;
}

void tone_control_set_step(bool treble, int step)
{
    int shift = treble ? 4 : 0;

    step = (step < -TONE_STEP_MAX) ? -TONE_STEP_MAX : ((step > TONE_STEP_MAX) ? TONE_STEP_MAX : step);
    unsigned nibble = (step < 0) ? (0x08u | (unsigned)-step) : (unsigned)step;

    settings.tone_controls = (uint8_t)((settings.tone_controls & ~(0x0F << shift)) | (nibble << shift));
}

void tone_control_reset(tone_control_t *t)
{
    for (int i = 0; i < 2; i++) {
        t->x1[i] = t->x2[i] = t->y1[i] = t->y2[i] = 0;
    }
}

static inline int32_t RAM_CODE biquad(tone_control_t *t, int i, const int16_t *c, int32_t x)
{
    int32_t y =
        ((c[0] * x) + (c[1] * t->x1[i]) + (c[2] * t->x2[i]) - (c[3] * t->y1[i]) - (c[4] * t->y2[i])) >> COEF_SHIFT;

    y = (y > STATE_MAX) ? STATE_MAX : ((y < -STATE_MAX) ? -STATE_MAX : y);
    t->x2[i] = t->x1[i];
    t->x1[i] = x;
    t->y2[i] = t->y1[i];
    t->y1[i] = y;
    return y;
}

int32_t RAM_CODE tone_control_sample(tone_control_t *t, int32_t s)
{
    const int16_t *bass = coefs(BASS, tone_control_step(false));
    const int16_t *treble = coefs(TREBLE, tone_control_step(true));

    if (bass) {
        s = biquad(t, 0, bass, s);
    }
    if (treble) {
        s = biquad(t, 1, treble, s);
    }
    return (s > 32767) ? 32767 : ((s < -32768) ? -32768 : s);
}

void RAM_CODE tone_control_block(tone_control_t *t, int16_t *x, int n)
{
    if (settings.tone_controls == 0) {
        return;
    }
    for (int k = 0; k < n; k++) {
        x[k] = (int16_t)tone_control_sample(t, x[k]);
    }
}

bool tone_control_on(void)
{
    return settings.tone_controls != 0;
}
