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
 * OpenDMR, service: the SSTV modes (#662), sstv_modes.h. The frames' parts from the specifications' tables (the
 * handbook's lines per minute check each frame's time: PD 160's colour is 195.584 ms, its table's 195.854 a typo).
 */

#include <stddef.h>

#include "sstv_modes.h"

#define T(hz, us)        {SSTV_PART_TONE, 0, (hz), (us)}
#define SYNC(us)         {SSTV_PART_SYNC, 0, 1200, (us)}
#define SEP(us)          {SSTV_PART_SEP, 0, 0, (us)}
#define SCAN(n, us)      {SSTV_PART_SCAN, (n), 0, (us)}
#define PD(c)            .colour = SSTV_COLOUR_YCC, .lines_frame = 2, .scans = 4, .parts = 6, \
                         .part = {SYNC(20000), T(1500, 2080), SCAN(0, c), SCAN(1, c), SCAN(2, c), SCAN(3, c)}
#define MARTIN(c)        .colour = SSTV_COLOUR_GBR, .lines_frame = 1, .scans = 3, .parts = 8, \
                         .part = {SYNC(4862), T(1500, 572), SCAN(0, c), T(1500, 572), SCAN(1, c), T(1500, 572), \
                                  SCAN(2, c), T(1500, 572)}
#define SCOTTIE(c)       .colour = SSTV_COLOUR_GBR, .lines_frame = 1, .scans = 3, .lead_us = 9000, .parts = 7, \
                         .part = {T(1500, 1500), SCAN(0, c), T(1500, 1500), SCAN(1, c), SYNC(9000), T(1500, 1500), \
                                  SCAN(2, c)}
#define W3(w)            .width = {(w), (w), (w), 0}, .record = 3 * (w)
#define W4(w)            .width = {(w), (w), (w), (w)}, .record = 4 * (w)

static const sstv_mode_info MODES[SSTV_MODES] = {
    [SSTV_ROBOT36] = {"Robot36", 8, SSTV_COLOUR_ROBOT36, 320, 240, 320, 1, 2, {320, 160, 0, 0}, 480, 0, 6,
                      {SYNC(9000), T(1500, 3000), SCAN(0, 88000), SEP(4500), T(1900, 1500), SCAN(1, 44000)}},
    [SSTV_ROBOT72] = {"Robot72", 12, SSTV_COLOUR_YCC, 320, 240, 320, 1, 3, {320, 160, 160, 0}, 640, 0, 9,
                      {SYNC(9000), T(1500, 3000), SCAN(0, 138000), T(1500, 4500), T(1900, 1500), SCAN(1, 69000),
                       T(2300, 4500), T(1900, 1500), SCAN(2, 69000)}},
    [SSTV_PD50] = {.name = "PD50", .vis = 93, .cols = 320, .lines = 256, .aspect_cols = 320, W4(320), PD(91520)},
    [SSTV_PD90] = {.name = "PD90", .vis = 99, .cols = 320, .lines = 256, .aspect_cols = 320, W4(320), PD(170240)},
    [SSTV_PD120] = {.name = "PD120", .vis = 95, .cols = 640, .lines = 496, .aspect_cols = 640, W4(640), PD(121600)},
    [SSTV_PD160] = {.name = "PD160", .vis = 98, .cols = 512, .lines = 400, .aspect_cols = 512, W4(512), PD(195584)},
    [SSTV_PD180] = {.name = "PD180", .vis = 96, .cols = 640, .lines = 496, .aspect_cols = 640, W4(640), PD(183040)},
    [SSTV_PD240] = {.name = "PD240", .vis = 97, .cols = 640, .lines = 496, .aspect_cols = 640, W4(640), PD(244480)},
    [SSTV_PD290] = {.name = "PD290", .vis = 94, .cols = 800, .lines = 616, .aspect_cols = 800, W4(800), PD(228800)},
    [SSTV_M1] = {.name = "M1", .vis = 44, .cols = 320, .lines = 256, .aspect_cols = 320, W3(320), MARTIN(146432)},
    [SSTV_M2] = {.name = "M2", .vis = 40, .cols = 160, .lines = 256, .aspect_cols = 320, W3(160), MARTIN(73216)},
    [SSTV_S1] = {.name = "S1", .vis = 60, .cols = 320, .lines = 256, .aspect_cols = 320, W3(320), SCOTTIE(138240)},
    [SSTV_S2] = {.name = "S2", .vis = 56, .cols = 160, .lines = 256, .aspect_cols = 320, W3(160), SCOTTIE(88064)},
    [SSTV_SDX] = {.name = "SDX", .vis = 76, .cols = 320, .lines = 256, .aspect_cols = 320, W3(320), SCOTTIE(345600)},
};

const sstv_mode_info *sstv_mode_get(sstv_mode mode)
{
    return ((unsigned)mode < SSTV_MODES) ? &MODES[mode] : NULL;
}

int sstv_mode_of_vis(int vis)
{
    for (int m = 0; m < SSTV_MODES; m++) {
        if (MODES[m].vis == vis) {
            return m;
        }
    }
    return -1;
}

uint32_t sstv_frame_us(const sstv_mode_info *m)
{
    uint32_t us = 0;
    for (int i = 0; i < m->parts; i++) {
        us += m->part[i].us;
    }
    return us;
}

uint32_t sstv_frames(const sstv_mode_info *m)
{
    return m->lines / m->lines_frame;
}

uint32_t sstv_image_us(const sstv_mode_info *m)
{
    return 910000 + m->lead_us + sstv_frames(m) * sstv_frame_us(m);
}

void sstv_vis_parts(int vis, sstv_part *out)
{
    static const sstv_part head[4] = {T(1900, 300000), T(1200, 10000), T(1900, 300000), T(1200, 30000)};
    int ones = 0;

    for (int i = 0; i < 4; i++) {
        out[i] = head[i];
    }
    for (int b = 0; b < 8; b++) {
        int bit = (b < 7) ? ((vis >> b) & 1) : (ones & 1); // the parity even
        ones += bit;
        out[4 + b] = (sstv_part)T(bit ? 1100 : 1300, 30000);
    }
    out[12] = (sstv_part)T(1200, 30000);
}

static uint8_t clamp8(int32_t v)
{
    return (uint8_t)((v < 0) ? 0 : ((v > 255) ? 255 : v));
}

// ITU-R BT.601: Y 16..235, the differences 16..240 about 128
static void ycc_rgb(int32_t y, int32_t cr, int32_t cb, uint8_t *rgb)
{
    y = 298 * (y - 16);
    cr -= 128;
    cb -= 128;
    rgb[0] = clamp8((y + 409 * cr + 128) >> 8);
    rgb[1] = clamp8((y - 100 * cb - 208 * cr + 128) >> 8);
    rgb[2] = clamp8((y + 516 * cb + 128) >> 8);
}

uint32_t sstv_scan_pixel(const sstv_mode_info *m, int s, uint32_t x)
{
    if (x >= m->cols) {
        x = m->cols - 1u;
    }
    return (m->width[s] < m->cols) ? (x >> 1) : x; // the colour differences of Robot 36 / 72 at half width
}

void sstv_line_rgb_src(const sstv_mode_info *m, int y, const sstv_line_src *src, uint32_t x0_q8, uint32_t step_q8,
                       int count, uint8_t *rgb)
{
    int luma = 0, cr = 1, cb = 2; // the scans of Y, R-Y, B-Y; -1: the pair's, -2: none (grey)

    if (m->colour == SSTV_COLOUR_ROBOT36) {
        int other = src->pair ? -1 : -2;
        cr = (y & 1) ? other : 1;
        cb = (y & 1) ? 1 : other;
    } else if ((m->colour == SSTV_COLOUR_YCC) && (m->lines_frame == 2)) {
        luma = (y & 1) ? 3 : 0;
    }
    for (int i = 0; i < count; i++, rgb += 3) {
        uint32_t x = (x0_q8 + (uint32_t)i * step_q8) >> 8;
        if (x >= m->cols) {
            x = m->cols - 1u;
        }
        if (m->colour == SSTV_COLOUR_GBR) {
            rgb[0] = src->scan[2][x - src->first[2]];
            rgb[1] = src->scan[0][x - src->first[0]];
            rgb[2] = src->scan[1][x - src->first[1]];
            continue;
        }
        uint8_t v[2];
        int which[2] = {cr, cb};
        for (int k = 0; k < 2; k++) {
            int s = which[k];
            if (s >= 0) {
                v[k] = src->scan[s][sstv_scan_pixel(m, s, x) - src->first[s]];
            } else if (s == -1) {
                v[k] = src->pair[sstv_scan_pixel(m, 1, x) - src->pair_first];
            } else {
                v[k] = 128;
            }
        }
        ycc_rgb(src->scan[luma][x - src->first[luma]], v[0], v[1], rgb);
    }
}

void sstv_line_rgb(const sstv_mode_info *m, int y, const uint8_t *rec, const uint8_t *pair, uint32_t x0_q8,
                   uint32_t step_q8, int count, uint8_t *rgb)
{
    sstv_line_src src = {.pair = pair ? pair + m->width[0] : NULL};
    const uint8_t *at = rec;

    for (int s = 0; s < m->scans; s++) {
        src.scan[s] = at;
        at += m->width[s];
    }
    sstv_line_rgb_src(m, y, &src, x0_q8, step_q8, count, rgb);
}
