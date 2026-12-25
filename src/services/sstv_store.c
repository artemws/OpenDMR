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
 * OpenDMR, service: the SSTV images in the data flash (#662), sstv_store.h. Written with the raw functions a page at a
 * time onto sectors erased beforehand (the next one erased when one is begun: no erase of up to 0.4 s between two
 * frames), read through the window.
 */

#include <string.h>

#include "flash.h"
#include "sstv_store.h"

#define VERSION    1
#define SLOT_SIZE  0x100000 // the received slot; the one to send runs to SSTV_STORE_END

uint32_t sstv_store_slot(int slot)
{
    return SSTV_STORE_BASE + ((slot == SSTV_SLOT_TX) ? SLOT_SIZE : 0);
}

static uint16_t le16(const uint8_t *p)
{
    return (uint16_t)(p[0] | (p[1] << 8));
}

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void put16(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void put32(uint8_t *p, uint32_t v)
{
    put16(p, v);
    put16(p + 2, v >> 16);
}

bool sstv_store_info(int slot, sstv_slot_info *info)
{
    uint8_t h[SSTV_SLOT_HEAD];
    uint8_t marks[64];
    uint32_t base = sstv_store_slot(slot);

    memset(info, 0, sizeof(*info));
    if (!flash_read(base, h, sizeof(h)) || (memcmp(h, "SSTV", 4) != 0) || (h[4] != VERSION)) {
        return false;
    }
    int mode = sstv_mode_of_vis(h[5]);
    const sstv_mode_info *m = sstv_mode_get((sstv_mode)mode);
    if ((m == NULL) || (le16(&h[8]) != m->cols) || (le16(&h[10]) != m->lines) || (le16(&h[12]) != sstv_frames(m)) ||
        (le16(&h[14]) != m->record)) {
        return false;
    }
    info->valid = true;
    info->mode = (sstv_mode)mode;
    info->frames = (uint16_t)sstv_frames(m);
    info->time = le32(&h[16]);
    info->freq = le32(&h[20]);
    info->offset = (int16_t)le16(&h[24]);
    // the frames come in order: the first not written ends them (the marks read a block at a time)
    for (uint32_t k = 0; k < info->frames; k += sizeof(marks)) {
        uint32_t n = ((info->frames - k) < sizeof(marks)) ? (info->frames - k) : sizeof(marks);
        if (!flash_read(base + SSTV_SLOT_MARKS + k, marks, n)) {
            break;
        }
        uint32_t i = 0;
        while ((i < n) && (marks[i] == 0x00)) {
            i++;
        }
        info->written = (uint16_t)(k + i);
        if (i < n) {
            break;
        }
    }
    (void)flash_read(base + SSTV_SLOT_END_MARK, &info->end, 1);
    return true;
}

bool sstv_store_record(int slot, const sstv_mode_info *m, int frame, uint8_t *record)
{
    if ((frame < 0) || ((uint32_t)frame >= sstv_frames(m))) {
        return false;
    }
    return flash_read(sstv_store_slot(slot) + SSTV_SLOT_DATA + (uint32_t)frame * m->record, record, m->record);
}

// the window's bytes programmed (raw), a page at a time
static bool program(uint32_t at, const uint8_t *data, uint32_t length)
{
    while (length > 0) {
        uint32_t n = FLASH_PAGE_SIZE - (at % FLASH_PAGE_SIZE);
        n = (n < length) ? n : length;
        if (!flash_program_raw(FLASH_WINDOW_BASE + at, data, n)) {
            return false;
        }
        at += n;
        data += n;
        length -= n;
    }
    return true;
}

static bool erase(uint32_t at)
{
    return flash_erase_sector_raw(FLASH_WINDOW_BASE + at);
}

bool sstv_store_begin(sstv_store_writer *w, int slot, sstv_mode mode, uint32_t time, uint32_t freq, int16_t offset)
{
    uint8_t h[SSTV_SLOT_HEAD];
    const sstv_mode_info *m = sstv_mode_get(mode);
    uint32_t base = sstv_store_slot(slot);

    w->slot = slot;
    w->m = m;
    memset(h, 0xFF, sizeof(h));
    memcpy(h, "SSTV", 4);
    h[4] = VERSION;
    h[5] = m->vis;
    put16(&h[8], m->cols);
    put16(&h[10], m->lines);
    put16(&h[12], sstv_frames(m));
    put16(&h[14], m->record);
    put32(&h[16], time);
    put32(&h[20], freq);
    put16(&h[24], (uint16_t)offset);
    // the header's sector, and the data's first two
    w->erased_to = base + SSTV_SLOT_DATA + 2 * FLASH_SECTOR_SIZE;
    return erase(base) && program(base, h, sizeof(h)) && erase(base + SSTV_SLOT_DATA) &&
           erase(base + SSTV_SLOT_DATA + FLASH_SECTOR_SIZE);
}

bool sstv_store_put(sstv_store_writer *w, int frame, const uint8_t *record)
{
    uint32_t base = sstv_store_slot(w->slot);
    uint32_t at = base + SSTV_SLOT_DATA + (uint32_t)frame * w->m->record;
    uint32_t end = at + w->m->record;
    uint8_t zero = 0;
    uint32_t limit = (w->slot == SSTV_SLOT_TX) ? SSTV_STORE_END : (base + SLOT_SIZE);

    if ((frame < 0) || ((uint32_t)frame >= sstv_frames(w->m)) || (end > limit)) {
        return false;
    }
    // the sectors it reaches erased, and one more ahead
    while ((w->erased_to < end + FLASH_SECTOR_SIZE) && (w->erased_to < limit)) {
        if (!erase(w->erased_to)) {
            return false;
        }
        w->erased_to += FLASH_SECTOR_SIZE;
    }
    return program(at, record, w->m->record) && program(base + SSTV_SLOT_MARKS + (uint32_t)frame, &zero, 1);
}

bool sstv_store_end(sstv_store_writer *w, uint8_t end)
{
    return program(sstv_store_slot(w->slot) + SSTV_SLOT_END_MARK, &end, 1);
}

bool sstv_store_clear(int slot)
{
    // erase the header sector: left as 0xFF, so sstv_store_info() no longer sees a "SSTV" header and the slot
    // reads as empty (the old data under it stays, unreachable, until a new write erases it again)
    return erase(sstv_store_slot(slot));
}
