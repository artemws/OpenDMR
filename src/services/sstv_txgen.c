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
 * OpenDMR, service: the SSTV audio (#662), sstv_txgen.h. Each part's end kept in Q16 samples from the start (the
 * parts' times in us: 8 kHz is 8 samples a ms, no rounding piles up); a scan's pixel is the one its time is in.
 * The sine from a quarter wave table, its phase carried from tone to tone.
 */

#include <string.h>

#include "sstv_txgen.h"

#define RATE 8000

// sin(2 pi k / 256), k 0..64, Q15
static const int16_t SIN_Q[65] = {
    0, 804, 1608, 2410, 3212, 4011, 4808, 5602, 6393, 7179, 7962, 8739, 9512, 10278, 11039, 11793, 12539, 13279,
    14010, 14732, 15446, 16151, 16846, 17530, 18204, 18868, 19519, 20159, 20787, 21403, 22005, 22594, 23170, 23731,
    24279, 24811, 25329, 25832, 26319, 26790, 27245, 27683, 28105, 28510, 28898, 29268, 29621, 29956, 30273, 30571,
    30852, 31113, 31356, 31580, 31785, 31971, 32137, 32285, 32412, 32521, 32609, 32678, 32728, 32757, 32767};

static int32_t sine(uint32_t phase)
{
    uint32_t i = phase >> 24; // 256 steps a cycle
    uint32_t frac = (phase >> 8) & 0xFFFF;
    uint32_t q = i & 63;
    int32_t a, b;

    switch (i >> 6) {
    case 0:
        a = SIN_Q[q];
        b = SIN_Q[q + 1];
        break;
    case 1:
        a = SIN_Q[64 - q];
        b = SIN_Q[63 - q];
        break;
    case 2:
        a = -SIN_Q[q];
        b = -SIN_Q[q + 1];
        break;
    default:
        a = -SIN_Q[64 - q];
        b = -SIN_Q[63 - q];
        break;
    }
    return a + (((b - a) * (int32_t)frac) >> 16);
}

static int64_t q16_of_us(uint32_t us)
{
    return ((int64_t)us * RATE * 65536) / 1000000;
}

// frame -1: the header, -2: the lead (1200 Hz, Scottie's starting sync), else the frame's parts
static const sstv_part LEAD = {SSTV_PART_SYNC, 0, 1200, 0};

static const sstv_part *part_now(const sstv_txgen *g)
{
    if (g->frame == -1) {
        return &g->vis[g->part];
    }
    if (g->frame == -2) {
        return &LEAD;
    }
    return &g->m->part[g->part];
}

void sstv_txgen_init(sstv_txgen *g, sstv_mode mode, int16_t amplitude)
{
    memset(g, 0, sizeof(*g));
    g->m = sstv_mode_get(mode);
    g->amplitude = amplitude;
    g->frames = (int)sstv_frames(g->m);
    sstv_vis_parts(g->m->vis, g->vis);
    g->frame = -1;
    g->part = 0;
    g->part_start = 0;
    g->part_end = q16_of_us(g->vis[0].us);
    g->ready[0] = g->ready[1] = 0;
}

// a frame's part begins: the frame's record checked at its first
static void frame_part(sstv_txgen *g)
{
    if (g->part == 0) {
        int b = g->frame & 1;
        if (g->ready[b] != g->frame + 1) {
            memset(g->rec[b], 128, g->m->record);
            g->late++;
        }
    }
    g->part_end += q16_of_us(g->m->part[g->part].us);
}

static void next_part(sstv_txgen *g)
{
    g->part_start = g->part_end;
    if (g->frame == -1) {
        if (++g->part < SSTV_VIS_PARTS) {
            g->part_end += q16_of_us(g->vis[g->part].us);
            return;
        }
        if (g->m->lead_us != 0) {
            g->frame = -2;
            g->part_end += q16_of_us(g->m->lead_us);
            return;
        }
        g->frame = 0;
        g->part = 0;
    } else if (g->frame == -2) {
        g->frame = 0;
        g->part = 0;
    } else if (++g->part >= g->m->parts) {
        g->part = 0;
        if (++g->frame >= g->frames) {
            g->done = true;
            return;
        }
    }
    frame_part(g);
}

int16_t sstv_txgen_sample(sstv_txgen *g)
{
    if (g->done) {
        return 0;
    }
    int64_t t = ((int64_t)g->n << 16) + 0x8000; // the sample's middle
    while (!g->done && (t >= g->part_end)) {
        next_part(g);
    }
    if (g->done) {
        return 0;
    }
    const sstv_part *p = part_now(g);
    uint32_t hz;
    switch (p->kind) {
    case SSTV_PART_SYNC:
        hz = 1200;
        break;
    case SSTV_PART_SEP:
        hz = (g->frame & 1) ? 2300 : 1500;
        break;
    case SSTV_PART_SCAN: {
        uint32_t w = g->m->width[p->scan];
        uint32_t at = 0;
        for (int s = 0; s < p->scan; s++) {
            at += g->m->width[s];
        }
        int64_t x = ((t - g->part_start) * w) / (g->part_end - g->part_start);
        uint8_t v = g->rec[g->frame & 1][at + (uint32_t)((x < (int64_t)w) ? x : (int64_t)w - 1)];
        hz = 1500u + (((uint32_t)v * 800u) + 127u) / 255u;
        break;
    }
    default:
        hz = p->hz;
        break;
    }
    g->n++;
    g->phase += (uint32_t)(((uint64_t)hz << 32) / RATE);
    return (int16_t)((sine(g->phase) * g->amplitude) >> 15);
}

bool sstv_txgen_done(const sstv_txgen *g)
{
    return g->done;
}

int sstv_txgen_wanted(const sstv_txgen *g)
{
    if (g->done) {
        return -1;
    }
    int now = (g->frame < 0) ? 0 : g->frame;
    for (int k = now; (k < now + 2) && (k < g->frames); k++) {
        if (g->ready[k & 1] != k + 1) {
            return k;
        }
    }
    return -1;
}

uint32_t sstv_txgen_progress(const sstv_txgen *g)
{
    return (g->frame < 0) ? 0u : (uint32_t)g->frame;
}
