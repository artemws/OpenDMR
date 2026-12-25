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

// The SSTV modes (#662), as the mode specifications have them (JL Barber, "Proposal for SSTV Mode Specifications",
// Dayton 2000; M. Bruchanov, "Image Communication on Short Waves", ch. 4, 5): each frame (sync to sync: a line, PD's
// two) as its parts in order, the same for the decoder (sstv_demod.c) and the transmitter (sstv_tx.c), so both time it
// alike. An image is kept as its frames' records (sstv_store.h): each colour scan of the frame at the mode's own
// width, one byte a pixel (0 black, 255 white: 1500 - 2300 Hz), in the order sent. No OS, no hardware.
#ifndef SSTV_MODES_H
#define SSTV_MODES_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    SSTV_ROBOT36, SSTV_ROBOT72, SSTV_PD50, SSTV_PD90, SSTV_PD120, SSTV_PD160, SSTV_PD180, SSTV_PD240, SSTV_PD290,
    SSTV_M1, SSTV_M2, SSTV_S1, SSTV_S2, SSTV_SDX, SSTV_MODES
} sstv_mode;

// How a record's scans make colours
typedef enum {
    SSTV_COLOUR_ROBOT36, // Y, then a colour difference at half width: R-Y on even frames, B-Y on odd ones
    SSTV_COLOUR_YCC,     // Robot 72: Y, R-Y, B-Y (the differences at half width); PD: Y, R-Y, B-Y, Y of the next line
    SSTV_COLOUR_GBR,     // Martin, Scottie: G, B, R
} sstv_colour;

enum {
    SSTV_PART_TONE, // hz for us
    SSTV_PART_SYNC, // 1200 Hz for us: the frame timed on its end
    SSTV_PART_SEP,  // Robot 36: 1500 Hz on even frames (R-Y follows), 2300 Hz on odd ones (B-Y), for us
    SSTV_PART_SCAN, // the record's scan scan (its width pixels) over us
};

typedef struct {
    uint8_t kind;   // SSTV_PART_x
    uint8_t scan;   // SSTV_PART_SCAN: which of the record's scans
    uint16_t hz;    // SSTV_PART_TONE
    uint32_t us;
} sstv_part;

#define SSTV_PARTS_MAX  9
#define SSTV_SCANS_MAX  4
#define SSTV_RECORD_MAX 3200 // PD 290: 4 x 800

typedef struct {
    char name[8];
    uint8_t vis;           // the VIS code (7 bits)
    sstv_colour colour;
    uint16_t cols;         // pixels a line
    uint16_t lines;
    uint16_t aspect_cols;  // the columns the image is seen as (M2, S2: 160 pixels shown 320 wide)
    uint8_t lines_frame;   // lines a frame (PD 2)
    uint8_t scans;         // scans a record
    uint16_t width[SSTV_SCANS_MAX]; // each scan's pixels
    uint16_t record;       // a record's bytes
    uint32_t lead_us;      // after the VIS header, before frame 0 (Scottie's starting sync)
    uint8_t parts;
    sstv_part part[SSTV_PARTS_MAX];
} sstv_mode_info;

const sstv_mode_info *sstv_mode_get(sstv_mode mode); // NULL: none
int sstv_mode_of_vis(int vis);                        // -1: not one of ours
uint32_t sstv_frame_us(const sstv_mode_info *m);      // a frame's time
uint32_t sstv_frames(const sstv_mode_info *m);        // frames an image
uint32_t sstv_image_us(const sstv_mode_info *m);      // the whole image, header included

// The VIS header (sstv_tx.c): leader, break, leader, start bit, 7 bits (the least first), even parity, stop bit
#define SSTV_VIS_PARTS 13
void sstv_vis_parts(int vis, sstv_part *out);

// Line y's colours from the records it needs (Robot 36: its own and its pair's; PD: the frame with it), pixels x0 to
// x1 - 1 of its cols, every step-th (Q8: 256 one pixel each), R G B each into rgb
// rec: the record of the frame of y; pair: Robot 36, the record of the other frame of y's pair (NULL: grey colour)
void sstv_line_rgb(const sstv_mode_info *m, int y, const uint8_t *rec, const uint8_t *pair, uint32_t x0_q8,
                   uint32_t step_q8, int count, uint8_t *rgb);

// The same from parts of the scans (the screen reads only the columns it shows from the flash): scan[s] holds the
// scan's pixels from first[s] on; pair: Robot 36, the other frame's colour difference from pair_first on (NULL: grey)
typedef struct {
    const uint8_t *scan[SSTV_SCANS_MAX];
    uint16_t first[SSTV_SCANS_MAX];
    const uint8_t *pair;
    uint16_t pair_first;
} sstv_line_src;

void sstv_line_rgb_src(const sstv_mode_info *m, int y, const sstv_line_src *src, uint32_t x0_q8, uint32_t step_q8,
                       int count, uint8_t *rgb);
// The pixel of scan s that column x (of cols) of line y takes (sstv_line_rgb_src() reads only these)
uint32_t sstv_scan_pixel(const sstv_mode_info *m, int s, uint32_t x);

#endif
