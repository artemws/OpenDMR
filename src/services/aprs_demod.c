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
 * OpenDMR, service: AFSK 1200 demodulation for the APRS receiver (#366), aprs_demod.h.
 */

#include <string.h>

#include "aprs_demod.h"

#define TABLE 40                // 8000 / 40 = 200 Hz steps: 1200 Hz 6 a sample, 2200 Hz 11
#define MARK_STEP 6
#define SPACE_STEP 11
#define BIT_STEP 644245094u     // 2^32 * 1200 / 8000
#define PULL 77                 // a tone change moves the bit clock 77 / 256 (0.3) of its error
#define RATE_SHIFT 8            // and, in the flags before a frame, its rate 1 / 256 of the error: a sender a few % off
#define RATE_SHIFT_DATA 12      // in the frame 1 / 4096, the rate set (noise moved it too much at a weak signal)
#define STEP_MAX (BIT_STEP / 16) // +-6 %
#define MIN_BYTES 17            // two addresses, control, PID, FCS
#define SAME_FRAME 4000         // the same FCS within 0.5 s: another slicer's copy

// cos, sin of 2 pi k / 40, Q14
static const int16_t COS[TABLE] = {
    16384, 16182, 15582, 14598, 13255, 11585, 9630, 7438, 5063, 2563, 0, -2563, -5063, -7438, -9630, -11585, -13255,
    -14598, -15582, -16182, -16384, -16182, -15582, -14598, -13255, -11585, -9630, -7438, -5063, -2563, 0, 2563, 5063,
    7438, 9630, 11585, 13255, 14598, 15582, 16182};

static const uint16_t GAIN[APRS_DEMOD_SLICERS] = {128, 179, 256, 358, 512}; // the space energy x this / 256

static uint16_t crc_x25(const uint8_t *p, int n)
{
    uint16_t crc = 0xFFFF;

    while (n-- > 0) {
        crc ^= *p++;
        for (int k = 0; k < 8; k++) {
            crc = (crc & 1) ? (uint16_t)((crc >> 1) ^ 0x8408) : (uint16_t)(crc >> 1);
        }
    }
    return crc;
}

void aprs_demod_init(aprs_demod *d, aprs_demod_cb cb, void *ctx)
{
    memset(d, 0, sizeof(*d));
    d->cb = cb;
    d->ctx = ctx;
}

// A flag ended the bits: the frame before it, if one
static void frame_end(aprs_demod *d, aprs_slicer *s)
{
    int bits = (int)s->bits - 7; // the flag's own 0 and six 1s went in
    int bytes = bits / 8;

    if (!s->in_frame || (bits % 8) || (bytes < MIN_BYTES)) {
        return;
    }
    if (crc_x25(s->frame, bytes) != 0xF0B8) {
        d->crc_errors++;
        return;
    }
    uint16_t fcs = (uint16_t)(s->frame[bytes - 2] | (s->frame[bytes - 1] << 8));

    if ((fcs == d->last_fcs) && ((d->n - d->last_n) < SAME_FRAME)) {
        return;
    }
    d->last_fcs = fcs;
    d->last_n = d->n;
    d->frames++;
    if (d->cb) {
        d->cb(d->ctx, s->frame, bytes - 2);
    }
}

// One bit (after NRZI) into the slicer's HDLC
static void hdlc_bit(aprs_demod *d, aprs_slicer *s, bool bit)
{
    if (bit) {
        if (++s->ones >= 7) { // an abort, or the channel idle
            s->ones = 7;
            s->in_frame = false;
            s->bits = 0;
            s->step = 0;
            return;
        }
    } else {
        if (s->ones == 6) { // a flag
            frame_end(d, s);
            s->in_frame = true;
            s->bits = 0;
            s->ones = 0;
            return;
        }
        if (s->ones == 5) { // a stuffed 0
            s->ones = 0;
            return;
        }
        s->ones = 0;
    }
    if (s->bits >= (APRS_DEMOD_FRAME_MAX + 1) * 8) { // too long: no frame
        s->in_frame = false;
        s->bits = 0;
    }
    uint8_t *b = &s->frame[s->bits >> 3];
    uint8_t m = (uint8_t)(1u << (s->bits & 7));

    *b = bit ? (uint8_t)(*b | m) : (uint8_t)(*b & ~m);
    s->bits++;
}

static void slicer_sample(aprs_demod *d, aprs_slicer *s, bool sign)
{
    if (sign != s->sign) { // a tone change: pull the clock's phase towards 0
        int32_t error = (int32_t)s->phase;

        s->phase -= (uint32_t)(((int64_t)error * PULL) >> 8);
        if (s->in_frame) { // the rate learnt after a flag only, not from the noise between frames (reset at an abort)
            s->step -= error >> ((s->bits < 8) ? RATE_SHIFT : RATE_SHIFT_DATA);
            s->step = (s->step > (int32_t)STEP_MAX) ? (int32_t)STEP_MAX
                    : ((s->step < -(int32_t)STEP_MAX) ? -(int32_t)STEP_MAX : s->step);
        }
        s->sign = sign;
    }
    uint32_t before = s->phase;

    s->phase += BIT_STEP + (uint32_t)s->step;
    if ((before < 0x80000000u) && (s->phase >= 0x80000000u)) { // the bit's middle
        hdlc_bit(d, s, sign == s->tone); // NRZI: the tone kept is a 1
        s->tone = sign;
    }
}

void aprs_demod_samples(aprs_demod *d, const int16_t *x, int count)
{
    for (int k = 0; k < count; k++) {
        d->dc += (((int32_t)x[k] << 8) - d->dc) >> 6;
        int32_t v = (int32_t)x[k] - (d->dc >> 8);

        v = (v > 32767) ? 32767 : ((v < -32767) ? -32767 : v);
        int16_t p[4] = {
            (int16_t)((v * COS[d->mark_i]) >> 17),
            (int16_t)((v * COS[(d->mark_i + TABLE / 4 * 3) % TABLE]) >> 17), // sin = cos 3/4 of a turn on
            (int16_t)((v * COS[d->space_i]) >> 17),
            (int16_t)((v * COS[(d->space_i + TABLE / 4 * 3) % TABLE]) >> 17),
        };
        d->mark_i = (uint8_t)((d->mark_i + MARK_STEP) % TABLE);
        d->space_i = (uint8_t)((d->space_i + SPACE_STEP) % TABLE);
        for (int c = 0; c < 4; c++) {
            d->sum[c] += p[c] - d->prod[c][d->w];
            d->prod[c][d->w] = p[c];
        }
        d->w = (uint8_t)((d->w + 1) % APRS_DEMOD_WINDOW);
        uint32_t mark = (uint32_t)(d->sum[0] * d->sum[0]) + (uint32_t)(d->sum[1] * d->sum[1]);
        uint32_t space = (uint32_t)(d->sum[2] * d->sum[2]) + (uint32_t)(d->sum[3] * d->sum[3]);

        d->n++;
        for (int i = 0; i < APRS_DEMOD_SLICERS; i++) {
            slicer_sample(d, &d->s[i], ((uint64_t)mark << 8) > (uint64_t)space * GAIN[i]);
        }
    }
}
