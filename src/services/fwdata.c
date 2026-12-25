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

// OpenDMR, service: the firmware data in the data flash (fwdata.h)

#include <string.h>
#include "crc.h"
#include "flash.h"
#include "fwdata.h"

#ifndef FWDATA_BUILD
#error "FWDATA_BUILD: the Makefile gives each build its number"
#endif

#define MAGIC "ODMRDAT1"

typedef struct {
    char magic[8];
    uint32_t build;
    const uint8_t *end; // raw address after the last byte
    uint32_t crc;       // CRC-32 (IEEE) of the bytes after the header, up to end: put in by tools/image/fwdata_seal.py
    uint32_t reserved[11];
} fwdata_header_t;
_Static_assert(sizeof(fwdata_header_t) == 64, "fwdata_header_t");

extern const uint8_t __fwdata_end[]; // ckcpu.ld

// The header goes into the data image (ckcpu.ld .fwdata_header, at FWDATA_ADDRESS), not into the program
static const fwdata_header_t header __attribute__((section(".fwdata_header"), used)) = {
    .magic = MAGIC,
    .build = FWDATA_BUILD,
    .end = __fwdata_end,
};

static const uint32_t build = FWDATA_BUILD; // in the program
static bool fwdata_valid; // (read over the cable: dm32dbg.py mr fwdata_valid)

void fwdata_check(void)
{
    fwdata_header_t h;
    uint8_t buffer[256];
    uint32_t end, crc = CRC32_IEEE.start;

    fwdata_valid = false;
    if (!flash_read_raw(FWDATA_ADDRESS, (uint8_t *)&h, sizeof(h)) || (memcmp(h.magic, MAGIC, 8) != 0) ||
        (h.build != build)) {
        return;
    }
    end = (uint32_t)h.end;
    if ((end < (FWDATA_ADDRESS + sizeof(h))) || (end > FWDATA_END)) {
        return;
    }
    for (uint32_t at = FWDATA_ADDRESS + sizeof(h); at < end; at += sizeof(buffer)) {
        uint32_t n = ((end - at) < sizeof(buffer)) ? (end - at) : sizeof(buffer);

        if (!flash_read_raw(at, buffer, n)) {
            return;
        }
        crc = crc32_add(&CRC32_IEEE, crc, buffer, n);
    }
    fwdata_valid = ((crc ^ CRC32_IEEE.xor_out) == h.crc);
}

bool fwdata_ok(void)
{
    return fwdata_valid;
}

bool fwdata_read(uint32_t address, void *data, uint32_t length)
{
    return fwdata_valid && (address >= FWDATA_ADDRESS) && (address < FWDATA_END) &&
           (length <= (FWDATA_END - address)) && flash_read_raw(address, data, length);
}
