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
 * OpenDMR, service: D-STAR's lists of the codeplug (dstar_lists.h): custom data blocks "DT" 14 and 15, each a version
 * byte (1), 3 reserved, then the entries; text ASCII, space padded (NUL / 0xFF read as spaces). An entry whose
 * callsign / YOUR is empty is none. Read from the flash when asked: the lists are short and seldom looked at.
 */

#include <string.h>
#include "flash.h"
#include "custom_data.h"
#include "dstar_lists.h"

#define VERSION 1

typedef struct {
    char call[8];
    char module;
    uint8_t reserved[3];
} repeater_t; // 12 bytes

typedef struct {
    char name[16];
    char your[8];
} contact_t; // 24 bytes

#define HEADER 4
_Static_assert(sizeof(repeater_t) == 12, "the CPS's layout");
_Static_assert(sizeof(contact_t) == 24, "the CPS's layout");

// n characters into out (n + 1): not printable as spaces, the trailing ones cut
static void text_of(const char *in, int n, char *out)
{
    int len = 0;

    for (int i = 0; i < n; i++) {
        char c = in[i];

        out[i] = ((c >= 0x20) && (c < 0x7F)) ? c : ' ';
        if (out[i] != ' ') {
            len = i + 1;
        }
    }
    out[len] = '\0';
}

// The entry index of a block of count entries of size bytes into entry; false: no block, another version, out of range
static bool entry_read(uint32_t type, int count, int size, int index, void *entry)
{
    uint32_t length;
    uint32_t address = custom_data_find(type, &length);
    uint8_t version;

    if ((address == 0) || (length != (uint32_t)(HEADER + (count * size))) || (index < 0) || (index >= count) ||
        !flash_read(address, &version, 1) || (version != VERSION)) {
        return false;
    }
    return flash_read(address + HEADER + (uint32_t)(index * size), (uint8_t *)entry, (uint32_t)size);
}

bool dstar_repeater_get(int number, char call[9], char *module)
{
    repeater_t r;

    if (!entry_read(CUSTOM_DATA_TYPE_DSTAR_REPEATERS, DSTAR_REPEATERS_MAX, sizeof(r), number - 1, &r)) {
        return false;
    }
    text_of(r.call, sizeof(r.call), call);
    *module = r.module;
    return (call[0] != '\0') && (r.module >= 'A') && (r.module <= 'Z');
}

bool dstar_contact_get(int index, char name[17], char your[9])
{
    contact_t c;

    if (!entry_read(CUSTOM_DATA_TYPE_DSTAR_CONTACTS, DSTAR_CONTACTS_MAX, sizeof(c), index, &c)) {
        return false;
    }
    text_of(c.name, sizeof(c.name), name);
    text_of(c.your, sizeof(c.your), your);
    return your[0] != '\0';
}

int dstar_contact_count(void)
{
    char name[17], your[9];
    int n = 0;

    while ((n < DSTAR_CONTACTS_MAX) && dstar_contact_get(n, name, your)) {
        n++;
    }
    return n;
}
