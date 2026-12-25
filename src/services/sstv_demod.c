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
 * OpenDMR, service: the SSTV decoder (#662), sstv_demod.h.
 *
 * The tone: the input mixed down by 1700 Hz (the middle of 1100 - 2300 Hz), a complex low pass (31 taps, flat to
 * +-800 Hz, -54 dB at 1500 Hz: the mixer's image and the voice band's ends out), the phase step from one sample to the
 * next (an integer atan2, under 1 Hz off), clamped to 900 - 2600 Hz (the discriminator's clicks of a weak signal
 * kept small). Everything after works on this tone, so the filter's delay is the same for all.
 *
 * The VIS header: the tone's 1 ms means, each one the possible end of a stop bit: the leader (1900 Hz, its mean the
 * tone's offset), start bit, 7 bits (1100 Hz 1, 1300 Hz 0, the least first), even parity, stop bit, 30 ms each, the
 * middle 20 ms of each read. The best fit of the next 10 ms is taken: its end the image's start.
 *
 * The lines: each frame (sync to sync: a line, PD's two) where the syncs say. A sync's end (1200 Hz to the porch's
 * 1500 Hz) found near where it is due; a straight line fitted to the good ones (the sender's clock against ours: no
 * slant), one found far from it not taken. The syncs' tone corrects the offset slowly (a satellite's Doppler left).
 * A pixel is the tone's mean over its time, at its mode's width: the record kept in the flash (sstv_store.h).
 */

#include <string.h>
#ifdef SSTV_DEBUG
#include <stdio.h>
#endif

#include "sstv_demod.h"

#define RATE       8000
#define MIX_STEP   17  // 1700 Hz: 17 of the table's 80 steps a sample
#define MIX_HZ     1700
#define TONE_MIN   900
#define TONE_MAX   2600
#define TICK       8   // samples a 1 ms mean
#define BIT_TICKS  30
#define VIS_TOL    80  // Hz a bit's tone may be off
#define VIS_OFFSET 300 // Hz the leader may be off (a mistuned or Doppler shifted signal)
#define VIS_FLAT   60  // the leader's mean deviation at most (Hz)
#define VIS_BEST   10  // ticks after a match: the best fit of them
#define VIS_AGAIN  400 // ticks after a header another is a new one
#define FIT_MIN    6   // good syncs before the line fitted to them is used
#define SYNC_AFTER 16  // samples after a sync's end it must be gone (2 ms)
#define SYNC_SOFT  300 // Hz under 1500 Hz a sample counts fully as sync
#define SYNC_EDGE  12  // samples the low pass smears an edge over, either side
#define LOST       30  // syncs in a row not found: the image ended

// cos(2 pi k / 80), Q15
static const int16_t COS80[80] = {
    32767, 32666, 32364, 31862, 31163, 30273, 29196, 27938, 26509, 24916, 23170, 21280, 19260, 17121, 14876, 12539,
    10126, 7649, 5126, 2571, 0, -2571, -5126, -7649, -10126, -12539, -14876, -17121, -19260, -21280, -23170, -24916,
    -26509, -27938, -29196, -30273, -31163, -31862, -32364, -32666, -32767, -32666, -32364, -31862, -31163, -30273,
    -29196, -27938, -26509, -24916, -23170, -21280, -19260, -17121, -14876, -12539, -10126, -7649, -5126, -2571, 0,
    2571, 5126, 7649, 10126, 12539, 14876, 17121, 19260, 21280, 23170, 24916, 26509, 27938, 29196, 30273, 31163,
    31862, 32364, 32666};

// the low pass: 1000 Hz, Hamming window, Q15
static const int16_t FIR[SSTV_FIR] = {
    -39, -67, -68, 0, 156, 324, 327, 0, -621, -1189, -1139, 0, 2249, 5022, 7322, 8216,
    7322, 5022, 2249, 0, -1139, -1189, -621, 0, 327, 324, 156, 0, -68, -67, -39};

// microseconds to Q16 samples
static int32_t q16(uint32_t us)
{
    return (int32_t)(((int64_t)us * RATE * 65536) / 1000000);
}

// atan(r), r 0..1 (Q15), in turns (65536 a turn): pi/4 r + 0.273 r (1 - r) radians, 0.004 rad at most off
static int32_t atan_turns(int32_t r)
{
    return (r >> 2) + ((((r * (32768 - r)) >> 15) * 2848) >> 15);
}

static int32_t atan2_turns(int32_t y, int32_t x)
{
    int32_t ax = (x < 0) ? -x : x;
    int32_t ay = (y < 0) ? -y : y;
    int32_t a;

    if ((ax | ay) == 0) {
        return 0;
    }
    if (ax >= ay) {
        a = atan_turns((int32_t)(((int64_t)ay << 15) / ax));
    } else {
        a = 16384 - atan_turns((int32_t)(((int64_t)ax << 15) / ay));
    }
    if (x < 0) {
        a = 32768 - a;
    }
    return (y < 0) ? -a : a;
}

// The tone of the next sample (Hz)
static int16_t tone_of(sstv_demod *d, int16_t x)
{
    int32_t c = COS80[d->nco];
    int32_t s = COS80[(d->nco + 60) % 80]; // sin: cos a quarter back
    d->nco = (uint8_t)((d->nco + MIX_STEP) % 80);
    d->fir_i[d->fir_at] = (int16_t)((x * c) >> 15);
    d->fir_q[d->fir_at] = (int16_t)(-((x * s) >> 15));
    d->fir_at = (uint8_t)((d->fir_at + 1) % SSTV_FIR);

    int32_t i = 0, q = 0;
    unsigned k = d->fir_at; // the oldest
    for (int t = 0; t < SSTV_FIR; t++) {
        i += d->fir_i[k] * FIR[t];
        q += d->fir_q[k] * FIR[t];
        k = (k + 1 == SSTV_FIR) ? 0 : k + 1;
    }
    i >>= 15;
    q >>= 15;
    // the phase step: z times the last z's conjugate
    int64_t re = (int64_t)i * d->last_i + (int64_t)q * d->last_q;
    int64_t im = (int64_t)q * d->last_i - (int64_t)i * d->last_q;
    d->last_i = i;
    d->last_q = q;
    while ((re > 0x3FFFFFFF) || (re < -0x3FFFFFFF) || (im > 0x3FFFFFFF) || (im < -0x3FFFFFFF)) {
        re >>= 4;
        im >>= 4;
    }
    int32_t hz = MIX_HZ + ((atan2_turns((int32_t)im, (int32_t)re) * RATE) >> 16);
    return (int16_t)((hz < TONE_MIN) ? TONE_MIN : ((hz > TONE_MAX) ? TONE_MAX : hz));
}

static int32_t tone_at(const sstv_demod *d, uint32_t at)
{
    return d->tone[at % SSTV_RING];
}

// ---- the VIS header -------------------------------------------------------------------------------------------

static int32_t tick_mean(const sstv_demod *d, uint32_t from, uint32_t to)
{
    int32_t sum = 0;
    for (uint32_t k = from; k < to; k++) {
        sum += d->ticks[k % SSTV_TICKS];
    }
    return sum / (int32_t)(to - from);
}

// The ticks up to end (exclusive) a header? Its code, its fit (the bits' deviation summed), the offset; -1: not one
static int vis_match(const sstv_demod *d, uint32_t end, int32_t *err, int32_t *offset)
{
    uint32_t bits0 = end - 10 * BIT_TICKS; // the start bit
    uint32_t lead_from = bits0 - 250, lead_to = bits0 - 10;
    int32_t lead = tick_mean(d, lead_from, lead_to);
    int32_t off = lead - 1900;
    int32_t flat = 0;

    if ((off > VIS_OFFSET) || (off < -VIS_OFFSET)) {
        return -1;
    }
    for (uint32_t k = lead_from; k < lead_to; k++) {
        int32_t dv = d->ticks[k % SSTV_TICKS] - lead;
        flat += (dv < 0) ? -dv : dv;
    }
    if (flat > VIS_FLAT * (int32_t)(lead_to - lead_from)) {
        return -1;
    }
    int code = 0, ones = 0;
    int32_t e = 0;
    for (int b = 0; b < 10; b++) {
        uint32_t s = bits0 + (uint32_t)b * BIT_TICKS;
        int32_t v = tick_mean(d, s + 5, s + 25) - off;
        int32_t want;
        if ((b == 0) || (b == 9)) {
            want = 1200;
        } else {
            want = (v < 1200) ? 1100 : 1300;
            if (want == 1100) {
                ones++;
                if (b < 8) {
                    code |= 1 << (b - 1);
                }
            }
        }
        int32_t dv = v - want;
        dv = (dv < 0) ? -dv : dv;
        if (dv > VIS_TOL) {
            return -1;
        }
        e += dv;
    }
    if (ones & 1) {
        return -1; // the parity: even
    }
    *err = e;
    *offset = off;
    return code;
}

static void image_start(sstv_demod *d, sstv_mode mode, uint32_t at, int32_t offset);

static void tick(sstv_demod *d, int16_t mean)
{
    d->ticks[d->ticks_n % SSTV_TICKS] = mean;
    d->ticks_n++;
    if (d->ticks_n < 10 * BIT_TICKS + 260) {
        return;
    }
    int32_t err, off;
    int code = vis_match(d, d->ticks_n, &err, &off);
    int mode = (code >= 0) ? sstv_mode_of_vis(code) : -1;
    if ((mode >= 0) && (!d->vis_seen || (err < d->vis_err))) {
        if (!d->vis_seen) {
            d->vis_left = VIS_BEST;
        }
        d->vis_seen = true;
        d->vis_mode = (uint8_t)mode;
        d->vis_err = err;
        d->vis_offset = off;
        d->vis_end = d->ticks_n * TICK;
    }
    if (d->vis_seen && (--d->vis_left == 0)) {
        d->vis_seen = false;
        // the same header matched again a few ms later (the stop bit and a sync run into one): not a new image
        if (!d->vis_any || ((d->vis_end - d->vis_last) > VIS_AGAIN * TICK)) {
            d->vis_any = true;
            d->vis_last = d->vis_end;
            image_start(d, (sstv_mode)d->vis_mode, d->vis_end, d->vis_offset);
        }
    }
}

// ---- the image ------------------------------------------------------------------------------------------------

// the frame's parts as items, timed from its start
static void layout(sstv_demod *d)
{
    const sstv_mode_info *m = d->info;
    uint32_t at = 0;
    uint16_t at_byte = 0;

    d->items = 0;
    d->sync_item = 0;
    for (int i = 0; i < m->parts; i++) {
        const sstv_part *p = &m->part[i];
        if (p->kind != SSTV_PART_TONE) {
            sstv_item *it = &d->item[d->items];
            it->kind = p->kind;
            it->scan = p->scan;
            it->at = q16(at);
            it->len = q16(p->us);
            it->width = 0;
            it->at_byte = 0;
            if (p->kind == SSTV_PART_SYNC) {
                d->sync_item = d->items;
            }
            if (p->kind == SSTV_PART_SCAN) {
                it->width = m->width[p->scan];
                it->at_byte = at_byte;
                at_byte = (uint16_t)(at_byte + it->width);
            }
            d->items++;
        }
        at += p->us;
    }
}

// Where frame k's sync ends (Q16): the line fitted to the good syncs, else the last one's distance kept
static int64_t sync_end_due(const sstv_demod *d, int k)
{
    int64_t nominal = d->base + d->period * k;
    if (d->good >= FIT_MIN) {
        int64_t n = d->good;
        int64_t den = n * d->skk - d->sk * d->sk;
        if (den > 0) {
            int64_t slope = ((n * d->skm - d->sk * d->sm) << 12) / den; // Q16 a frame
            int64_t at = ((d->sm << 12) - slope * d->sk) / n;          // Q16
            return nominal + at + slope * k;
        }
    }
    return nominal + d->resid;
}

static int64_t frame_start_of(const sstv_demod *d, int k)
{
    const sstv_item *s = &d->item[d->sync_item];
    return sync_end_due(d, k) - s->at - s->len;
}

static void image_start(sstv_demod *d, sstv_mode mode, uint32_t at, int32_t offset)
{
    const sstv_mode_info *m = sstv_mode_get(mode);

    if (d->active) {
        d->active = false;
        if (d->on_end) {
            d->on_end(d->ctx, false);
        }
    }
    d->mode = mode;
    d->info = m;
    d->offset = (int16_t)offset;
    d->frames = (int)sstv_frames(m);
    d->period = q16(sstv_frame_us(m));
    layout(d);
    const sstv_item *s = &d->item[d->sync_item];
    d->base = ((int64_t)at << 16) + q16(m->lead_us) + s->at + s->len; // frame 0's sync end, as the header has it
    d->resid = 0;
    d->good = 0;
    d->sk = d->skk = d->sm = d->skm = 0;
    d->misses = 0;
    d->frame = 0;
    d->item_at = 0;
    d->col = 0;
    d->sync_hist = 0;
    d->sync_quality = 0;
    memset(d->record, 128, sizeof(d->record));
    d->frame_start = frame_start_of(d, 0);
    d->active = true;
    if (d->on_start) {
        d->on_start(d->ctx, mode, d->offset);
    }
}

static uint8_t clamp8(int32_t v)
{
    return (uint8_t)((v < 0) ? 0 : ((v > 255) ? 255 : v));
}

static void image_end(sstv_demod *d, bool complete)
{
    d->active = false;
    if (d->on_end) {
        d->on_end(d->ctx, complete);
    }
}

static int32_t sync_soft(const sstv_demod *d, uint32_t at)
{
    int32_t v = 1500 - (tone_at(d, at) - d->offset);
    return (v < 0) ? 0 : ((v > SYNC_SOFT) ? SYNC_SOFT : v);
}

// The sync's end where the score put it is where the low pass's smeared edge is over: the edge's middle is where the
// SYNC_AFTER samples before it have the most sync over those after it (a step's middle, the low pass symmetric)
static uint32_t edge_centre(const sstv_demod *d, uint32_t t0)
{
    int32_t before = 0, after = 0;
    uint32_t from = t0 - SYNC_AFTER, to = t0 + 4;
    for (uint32_t k = from - SYNC_AFTER; k < from; k++) {
        before += sync_soft(d, k);
    }
    for (uint32_t k = from; k < from + SYNC_AFTER; k++) {
        after += sync_soft(d, k);
    }
    int32_t best = -0x7FFFFFFF;
    uint32_t best_t = t0;
    for (uint32_t t = from; t <= to; t++) {
        if (before - after > best) {
            best = before - after;
            best_t = t;
        }
        int32_t s = sync_soft(d, t);
        before += s - sync_soft(d, t - SYNC_AFTER);
        after += sync_soft(d, t + SYNC_AFTER) - s;
    }
    return best_t;
}

// Frame k's sync: its end looked for within +-window samples of where it is due. False: the samples not in yet
static bool sync_read(sstv_demod *d, const sstv_item *it)
{
    int64_t due = sync_end_due(d, d->frame);
    int32_t len = (it->len + 0x8000) >> 16;
    int32_t window = (d->good >= FIT_MIN) ? 24 : ((d->frame == 0) ? 160 : 48);
    uint32_t centre = (uint32_t)((due + 0x8000) >> 16);
    uint32_t from = centre - (uint32_t)window, to = centre + (uint32_t)window;

    if ((int32_t)(d->n - (to + SYNC_AFTER)) < 0) {
        return false;
    }
    // score(t) = the sync's samples before t - twice those of SYNC_AFTER after it, slid along
    int32_t in = 0, after = 0;
    for (uint32_t k = from - (uint32_t)len; k < from; k++) {
        in += sync_soft(d, k);
    }
    for (uint32_t k = from; k < from + SYNC_AFTER; k++) {
        after += sync_soft(d, k);
    }
    int32_t best = -0x7FFFFFFF, best_in = 0, best_after = 0;
    uint32_t best_t = centre;
    for (uint32_t t = from; t <= to; t++) {
        int32_t score = in - 2 * after * len / SYNC_AFTER;
        if (score > best) {
            best = score;
            best_t = t;
            best_in = in;
            best_after = after;
        }
        int32_t s = sync_soft(d, t);
        in += s - sync_soft(d, t - (uint32_t)len);
        after += sync_soft(d, t + SYNC_AFTER) - s;
    }
    bool found = (best_in >= (SYNC_SOFT / 2) * len) && (best_after <= (SYNC_SOFT / 4) * SYNC_AFTER);
    if (found) {
        best_t = edge_centre(d, best_t);
    }
    int64_t m = (int64_t)best_t << 16;
    int64_t r = m - due;
    if (found && (d->good >= FIT_MIN) && ((r > (16 << 16)) || (r < -(16 << 16)))) {
        found = false; // far from the fitted line: noise
    }
#ifdef SSTV_DEBUG
    printf("frame %d due %ld best %u in %ld after %ld found %d off %d\n", d->frame, (long)(due >> 16), best_t,
           (long)best_in, (long)best_after, found, d->offset);
#endif
    d->sync_hist = (d->sync_hist << 1) | (found ? 1u : 0u);
    d->sync_quality = (uint8_t)((__builtin_popcount(d->sync_hist & 0xFFFFu) * 100) / 16);
    if (!found) {
        d->misses++;
        if ((d->good >= FIT_MIN) && (d->misses > LOST / 2)) {
            d->good = 0; // lost: the fit again from the syncs to come
            d->sk = d->skk = d->sm = d->skm = 0;
        }
        return true;
    }
    d->misses = 0;
    // the sync's tone: the offset followed (1/8 a sync)
    int32_t sum = 0, cnt = 0;
    uint32_t edge = (len >= 4 * SYNC_EDGE) ? SYNC_EDGE : (uint32_t)len / 4; // the low pass's edges left out
    for (uint32_t k = best_t - (uint32_t)len + edge; k < best_t - edge; k++) {
        sum += tone_at(d, k);
        cnt++;
    }
    if (cnt > 0) {
        int32_t err = sum / cnt - d->offset - 1200;
        if ((err < 150) && (err > -150)) {
            d->offset = (int16_t)(d->offset + err / 8);
        }
    }
    int64_t y = (m - (d->base + d->period * d->frame)) >> 12; // Q4
    d->good++;
    d->sk += d->frame;
    d->skk += (int64_t)d->frame * d->frame;
    d->sm += y;
    d->skm += (int64_t)d->frame * y;
    d->resid = y << 12;
    return true;
}

// the item's columns as far as the samples go; true: all done
static bool colour_read(sstv_demod *d, const sstv_item *it)
{
    int64_t a0 = d->frame_start + it->at;
    uint8_t *out = &d->record[it->at_byte];
    while (d->col < it->width) {
        int64_t a = a0 + ((int64_t)it->len * d->col) / it->width;
        int64_t b = a0 + ((int64_t)it->len * (d->col + 1)) / it->width;
        uint32_t ia = (uint32_t)((a + 0xFFFF) >> 16), ib = (uint32_t)((b + 0xFFFF) >> 16);
        if (ib <= ia) {
            ib = ia + 1;
        }
        if ((int32_t)(d->n - ib) < 0) {
            return false;
        }
        if ((int32_t)(d->n - ia) > SSTV_RING) {
            ia = d->n - SSTV_RING; // fell behind (not expected): what is left
        }
        int32_t sum = 0;
        for (uint32_t k = ia; k < ib; k++) {
            sum += tone_at(d, k);
        }
        int32_t hz = sum / (int32_t)(ib - ia) - d->offset;
        out[d->col++] = clamp8(((hz - 1500) * 255 + 400) / 800);
    }
    d->col = 0;
    return true;
}

static void image_run(sstv_demod *d)
{
    while (d->active) {
        const sstv_item *it = &d->item[d->item_at];
        bool done;
        if (it->kind == SSTV_PART_SYNC) {
            done = sync_read(d, it);
            if (done) {
                d->frame_start = frame_start_of(d, d->frame);
            }
        } else if (it->kind == SSTV_PART_SEP) {
            done = true; // Robot 36's colour difference: by the frame's parity (sstv_modes.h)
        } else {
            done = colour_read(d, it);
        }
        if (!done) {
            return;
        }
        if (++d->item_at < d->items) {
            continue;
        }
        if (d->on_frame) {
            d->on_frame(d->ctx, d->frame, d->record);
        }
        d->item_at = 0;
        if ((++d->frame >= d->frames) || (d->misses >= LOST)) {
            image_end(d, d->frame >= d->frames);
            return;
        }
        d->frame_start = frame_start_of(d, d->frame);
    }
}

// ---- the interface --------------------------------------------------------------------------------------------

void sstv_demod_init(sstv_demod *d, sstv_start_cb on_start, sstv_frame_cb on_frame, sstv_end_cb on_end, void *ctx)
{
    memset(d, 0, sizeof(*d));
    d->on_start = on_start;
    d->on_frame = on_frame;
    d->on_end = on_end;
    d->ctx = ctx;
}

void sstv_demod_samples(sstv_demod *d, const int16_t *x, int count)
{
    for (int i = 0; i < count; i++) {
        int16_t hz = tone_of(d, x[i]);
        d->tone[d->n % SSTV_RING] = hz;
        d->n++;
        d->tick_sum += hz;
        if (++d->tick_fill == TICK) {
            tick(d, (int16_t)(d->tick_sum / TICK));
            d->tick_sum = 0;
            d->tick_fill = 0;
        }
    }
    image_run(d);
}

void sstv_demod_stop(sstv_demod *d)
{
    if (d->active) {
        image_end(d, false);
    }
    d->vis_seen = false;
}
