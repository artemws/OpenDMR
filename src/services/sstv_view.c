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
 * OpenDMR, service: an SSTV image line from the flash (#662), sstv_view.h. The output pixels go in chunks whose
 * columns span at most SPAN of the image: of each scan the part those take (sstv_scan_pixel()) is read, then
 * sstv_line_rgb_src() makes the colours. A fit view of 640 columns: some 7 chunks a line, a read of each scan in each.
 */

#include "flash.h"
#include "sstv_store.h"
#include "sstv_view.h"

#define SPAN 96 // image columns a chunk

static uint8_t part[SSTV_SCANS_MAX + 1][SPAN]; // the scans' parts, the last: Robot 36's pair

static bool read_part(uint32_t record, const sstv_mode_info *m, int s, uint32_t xa, uint32_t xb, uint8_t *to,
                      uint16_t *first)
{
    uint32_t at = record;
    uint32_t a = sstv_scan_pixel(m, s, xa);
    uint32_t b = sstv_scan_pixel(m, s, xb);

    for (int k = 0; k < s; k++) {
        at += m->width[k];
    }
    *first = (uint16_t)a;
    return flash_read(at + a, to, b - a + 1u);
}

bool sstv_view_line(int slot, const sstv_mode_info *m, int frames, int line, uint32_t x0_q8, uint32_t step_q8,
                    int count, uint8_t *rgb)
{
    int frame = line / m->lines_frame;
    uint32_t data = sstv_store_slot(slot) + SSTV_SLOT_DATA;
    int pair = frame ^ 1;
    bool has_pair = (m->colour == SSTV_COLOUR_ROBOT36) && (pair < frames);
    // output pixels a chunk: their columns within SPAN
    int chunk = (step_q8 == 0) ? count : (int)(((uint32_t)(SPAN - 1) << 8) / step_q8);

    if ((frame >= frames) || (line >= m->lines)) {
        return false;
    }
    chunk = (chunk < 1) ? 1 : chunk;
    for (int i = 0; i < count; i += chunk) {
        int n = (count - i < chunk) ? (count - i) : chunk;
        uint32_t x0 = x0_q8 + (uint32_t)i * step_q8;
        uint32_t xa = x0 >> 8;
        uint32_t xb = (x0 + (uint32_t)(n - 1) * step_q8) >> 8;
        sstv_line_src src = {0};

        xa = (xa < m->cols) ? xa : (m->cols - 1u);
        xb = (xb < m->cols) ? xb : (m->cols - 1u);
        for (int s = 0; s < m->scans; s++) {
            if (!read_part(data + (uint32_t)frame * m->record, m, s, xa, xb, part[s], &src.first[s])) {
                return false;
            }
            src.scan[s] = part[s];
        }
        if (has_pair && read_part(data + (uint32_t)pair * m->record, m, 1, xa, xb, part[SSTV_SCANS_MAX],
                                  &src.pair_first)) {
            src.pair = part[SSTV_SCANS_MAX];
        }
        sstv_line_rgb_src(m, line, &src, x0, step_q8, n, rgb + (3 * i));
    }
    return true;
}
