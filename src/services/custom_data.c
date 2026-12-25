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
 * OpenDMR, service: the OpenGD77 custom data blocks of the codeplug (the main firmware's codeplugGetCustomData()
 * / codeplugSetCustomData()): satellite keps, themes, and settings of ours (keymap, skip list, ...).
 *
 * An area without the "OpenGD77" header (a radio from the factory, after another firmware, or whose codeplug our CPS
 * wrote without custom data) gets one at the first write, as the CPS makes it (codeplug.js storeCustomBlock()):
 * else the settings kept there were never saved (#210). A chain of blocks broken before its free slot is cleared
 * from the break at the first new block, as the CPS's repairCustomData() does (#223).
 */

#include <string.h>
#include "flash.h"
#include "custom_data.h"
#include "debug_log.h"

#define BASE        (128 * 1024) // the "flash" part of the codeplug (codeplug.c FLASH_PART_OFFSET)
#define FIRST_BLOCK 12           // after the magic
#define END         0x10000      // the blocks are below this
#define EMPTY       0xFFFFFFFFUL
#define VERSION     1            // after the magic, as the CPS writes it

typedef struct {
    uint32_t type;
    uint32_t length;
} header_t;

static bool has_header(void)
{
    char magic[8];

    return flash_read(BASE, (uint8_t *)magic, sizeof(magic)) && (memcmp(magic, "OpenGD77", 8) == 0);
}

// [from, to) set to 0xFF, in the caller's batch
static bool erase_range(uint32_t from, uint32_t to)
{
    uint8_t erased[64];
    bool ok = true;

    memset(erased, 0xFF, sizeof(erased));
    while (from < to) {
        uint32_t n = ((to - from) > sizeof(erased)) ? sizeof(erased) : (to - from);

        ok = flash_write(BASE + from, erased, n) && ok;
        from += n;
    }
    return ok;
}

// The area cleared from the sector at `from` to its end (whatever is there would read as blocks), the header written
// with the first sector. From the last sector to the first: a power cut before the one of `from` leaves the area as
// it was (no header, or the break before `from`), and the next write does it again
static bool clear_from(uint32_t from)
{
    static const uint8_t header[FIRST_BLOCK] = {'O', 'p', 'e', 'n', 'G', 'D', '7', '7', VERSION, 0, 0, 0};
    bool ok = true;

    for (uint32_t sector = END; sector > from;) {
        sector -= FLASH_SECTOR_SIZE;
        flash_batch_start(); // one sector write, none when it is erased already
        ok = erase_range(sector, sector + FLASH_SECTOR_SIZE) && ok;
        if (sector == 0) {
            ok = flash_write(BASE, header, sizeof(header)) && ok;
        }
        ok = flash_batch_end() && ok;
    }
    return ok;
}

// The address of the block of that type, from BASE (EMPTY: the free slot, type and length 0xFFFFFFFF); 0: none.
// *broken (when not NULL): the header where the chain breaks (a length of 0, or one past the area: 0xFFFFFFFF too),
// as the CPS's customDataDamage() sees it
static uint32_t find_block(uint32_t type, header_t *header, uint32_t *broken)
{
    uint32_t address = FIRST_BLOCK;

    if (!has_header()) {
        return 0;
    }

    while ((address + sizeof(*header)) <= END) {
        if (!flash_read(BASE + address, (uint8_t *)header, sizeof(*header))) {
            return 0;
        }
        if ((header->type == EMPTY) && (header->length == EMPTY)) {
            return (type == EMPTY) ? address : 0; // the chain's end
        }
        if (header->length > (END - address - sizeof(*header))) {
            break;
        }
        if ((header->type == type) && (type != EMPTY)) {
            return address; // of length 0 too, as before: its reader decides (satellite.c reads its records)
        }
        if (header->length == 0) {
            break;
        }
        address += sizeof(*header) + header->length;
    }
    if (broken && ((address + sizeof(*header)) <= END)) {
        *broken = address;
    }
    return 0;
}

uint32_t custom_data_find(uint32_t type, uint32_t *length)
{
    header_t header;
    uint32_t address = find_block(type, &header, NULL);

    if (address == 0) {
        return 0;
    }
    if (length) {
        *length = header.length;
    }
    return BASE + address + sizeof(header);
}

bool custom_data_read(uint32_t type, uint8_t *data, uint32_t length)
{
    header_t header;
    uint32_t address = find_block(type, &header, NULL);

    return (address != 0) && (header.length == length) && flash_read(BASE + address + sizeof(header), data, length);
}

// Where the chain of blocks stops, and why, into the debug log (a block could not be added)
static void log_chain(void)
{
    header_t header;
    uint32_t address = FIRST_BLOCK;
    int blocks = 0;

    while ((address + sizeof(header)) <= END) {
        if (!flash_read(BASE + address, (uint8_t *)&header, sizeof(header))) {
            debug_log("custom data: not read at 0x%lx", (unsigned long)address);
            return;
        }
        if ((header.type == EMPTY) && (header.length == EMPTY)) {
            debug_log("custom data: %d blocks, free from 0x%lx", blocks, (unsigned long)address);
            return;
        }
        if ((header.length == 0) || (header.length > (END - address - sizeof(header)))) {
            debug_log("custom data: %d blocks, broken at 0x%lx: type %08lx length %lu", blocks, (unsigned long)address,
                      (unsigned long)header.type, (unsigned long)header.length);
            return;
        }
        blocks++;
        address += sizeof(header) + header.length;
    }
    debug_log("custom data: %d blocks, full", blocks);
}

bool custom_data_write(uint32_t type, const uint8_t *data, uint32_t length)
{
    header_t header;
    uint32_t address = find_block(type, &header, NULL);
    uint32_t broken = 0;
    uint32_t next = 0;
    bool ok = true;
    bool fresh = (address == 0) || (header.length == 0); // length 0: ours, but the chain breaks at it

    if (fresh) { // a new one goes into the first empty slot, or where the chain breaks
        if (address != 0) {
            broken = address;
        } else if (!has_header() && !clear_from(0)) {
            debug_log("custom data: no header, none made: block %08lx not written", (unsigned long)type);
            return false;
        } else {
            address = find_block(EMPTY, &header, &broken);
        }
        if (broken != 0) {
            address = broken;
        }
        if ((address == 0) || ((address + sizeof(header) + length) >= END)) {
            debug_log("custom data: no room for block %08lx (%lu bytes)", (unsigned long)type, (unsigned long)length);
            log_chain();
            return false;
        }
        header.type = type;
        header.length = length;
    }
    if (header.length != length) {
        debug_log("custom data: block %08lx is %lu bytes, not %lu: not written", (unsigned long)type,
                  (unsigned long)header.length, (unsigned long)length);
        return false;
    }

    // Broken there: no block after it can be read (nor by the CPS), so the new one goes there with the rest cleared,
    // the sectors after the break's first, the break's own in the same sector write as the new block. A power cut in
    // that sector write loses what is before the break in it, as any write there can; once per radio, up to 16 sector
    // erases (~1.3 s): at power off it may not finish, and the next write does it again
    if (broken != 0) {
        header_t bad;

        if (flash_read(BASE + broken, (uint8_t *)&bad, sizeof(bad))) {
            debug_log("custom data: broken at 0x%lx (%08lx, %08lx), cleared for %08lx", (unsigned long)broken,
                      (unsigned long)bad.type, (unsigned long)bad.length, (unsigned long)type);
        }
        next = (broken | (FLASH_SECTOR_SIZE - 1)) + 1;
        if (!clear_from(next)) {
            debug_log("custom data: the area after 0x%lx not cleared: block %08lx not written", (unsigned long)next,
                      (unsigned long)type);
            return false;
        }
    }
    flash_batch_start();
    if (broken != 0) {
        ok = erase_range(broken, next);
    }
    ok = flash_write(BASE + address, (const uint8_t *)&header, sizeof(header)) && ok;
    if (data) {
        ok = flash_write(BASE + address + sizeof(header), data, length) && ok;
    } else {
        ok = erase_range(address + sizeof(header), address + sizeof(header) + length) && ok;
    }
    ok = flash_batch_end() && ok;
    if (!ok) {
        debug_log("custom data: block %08lx at 0x%lx: the flash write failed", (unsigned long)type,
                  (unsigned long)address);
    }
    return ok;
}
