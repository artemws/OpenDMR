/*
 * Copyright (C) 2026      OpenDM32 contributors
 * Copyright (C) 2026      Junqiang Shi, VA3BPF / BG8AM
 *
 * Redistribution and use in source and binary forms, with or without modification, are permitted provided that the following conditions
 * are met:
 *
 * 1. Redistributions of source code must retain the above copyright notice, this list of conditions and the following disclaimer.
 *
 * 2. Redistributions in binary form must reproduce the above copyright notice, this list of conditions and the following disclaimer
 *    in the documentation and/or other materials provided with the distribution.
 *
 * 3. Neither the name of the copyright holder nor the names of its contributors may be used to endorse or promote products derived
 *    from this software without specific prior written permission.
 *
 * 4. Use of this source code or binary releases for commercial purposes is strictly forbidden. This includes, without limitation,
 *    incorporation in a commercial product or incorporation into a product or project which allows commercial use.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON
 * ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE
 * USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

/*
 * OpenDMR, graphics: the font files in the data flash (docs/i18n.en.md). From firmware/dh4570_IAP/user/SOURCE/
 * graphics/gfxFontExt.c; the files are made by tools/fonts/mkfont_pack.py and written by the CPS, with a directory
 * sector before them.
 *
 * RAM is short: only the directory and the font tables are kept, the glyphs are looked up (binary search in the
 * sorted codes) and decoded straight from the flash; a few lookups are cached, as the same characters come back on
 * each redraw.
 */

#include <string.h>
#include "flash.h"
#include "framebuffer.h"
#include "font_cjk.h"
#include "util.h"

#define DIRECTORY_MAGIC "DM32FDIR"
#define FILE_MAGIC      "DM32FNT1"
#define FILES_MAX       16
#define FONTS_MAX       32
#define FILE_HEADER     64
#define NAME_SIZE       8
#define RECORD_SIZE     8
#define SIZE_OVER_ASCENT 2 // a built-in font's pixel size, about: its ascent + this (32 px bold: 30, 24 px: 23)
#define CACHE_SIZE      128 // glyphs looked up (16 bytes each): a menu page has 40 - 60 Han characters, each found by a
                            // binary search in the SPI flash (about 12 reads) on a miss, once per window drawn

typedef struct {
    uint32_t codes; // flash addresses
    uint32_t records;
    uint32_t base;
    uint16_t count;
    uint8_t size;
} cjk_font_t;

typedef struct {
    char name[NAME_SIZE + 1];
    uint32_t gb2312;     // flash address of its GB2312 table, 0: none
    uint8_t first_font;  // its fonts in fonts[]
    uint8_t font_count;
} font_file_t;

typedef struct {
    uint16_t code;
    uint8_t font; // 0xFF: free
    bool found;
    font_cjk_glyph_t glyph;
} cache_entry_t;

static enum {
    NOT_READ = 0,
    PRESENT,
    ABSENT
} state = NOT_READ;
static font_file_t files[FILES_MAX];
static uint8_t file_count;
static cjk_font_t fonts[FONTS_MAX];
static uint8_t font_count;
static char preferred_name[NAME_SIZE + 1];
static int preferred = -1; // the file of preferred_name
static cache_entry_t cache[CACHE_SIZE];

static uint32_t get_le32(const uint8_t *p)
{
    return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void find_preferred(void)
{
    preferred = -1;
    for (int i = 0; (i < file_count) && (preferred_name[0] != '\0'); i++) {
        if (strcmp(files[i].name, preferred_name) == 0) {
            preferred = i;
        }
    }
}

// One file of the directory: its header must agree with the entry; its fonts go to fonts[]
static void read_file(const uint8_t *entry)
{
    font_file_t *f = &files[file_count];
    uint32_t address = get_le32(&entry[8]);
    uint32_t length = get_le32(&entry[12]);
    uint8_t header[FILE_HEADER];
    uint32_t table, count;

    if ((address < FONT_FLASH_ADDRESS) || (address >= FONT_FLASH_END) || (length < FILE_HEADER) ||
        (length > (FONT_FLASH_END - address)) || !flash_read_raw(address, header, sizeof(header)) ||
        (memcmp(header, FILE_MAGIC, 8) != 0) || (get_le32(&header[8]) != length) ||
        (memcmp(&header[16], entry, NAME_SIZE) != 0)) {
        return;
    }
    memcpy(f->name, entry, NAME_SIZE);
    f->name[NAME_SIZE] = '\0';
    f->gb2312 = get_le32(&header[36]);
    f->gb2312 = ((f->gb2312 != 0) && (f->gb2312 < length)) ? (address + f->gb2312) : 0;
    f->first_font = font_count;
    f->font_count = 0;
    count = header[32];
    table = get_le32(&header[40]);
    if ((table + (count * 8)) > length) {
        return;
    }
    for (uint32_t i = 0; (i < count) && (font_count < FONTS_MAX); i++) {
        uint8_t e[8];
        cjk_font_t *font = &fonts[font_count];
        uint32_t offset;

        if (!flash_read_raw(address + table + (i * 8), e, sizeof(e))) {
            return;
        }
        offset = get_le32(e);
        font->count = e[4] | (e[5] << 8);
        font->size = e[6];
        if ((offset >= length) || (font->count == 0)) {
            continue;
        }
        font->base = address + offset;
        font->codes = font->base;
        font->records = font->base + (((font->count * 2) + 3) & ~3);
        font_count++;
        f->font_count++;
    }
    file_count++;
}

static bool read_directory(void)
{
    if (state == NOT_READ) {
        uint8_t header[12];

        state = ABSENT;
        file_count = 0;
        font_count = 0;
        memset(cache, 0xFF, sizeof(cache));

        if (flash_read_raw(FONT_DIRECTORY_ADDRESS, header, sizeof(header)) &&
            (memcmp(header, DIRECTORY_MAGIC, 8) == 0)) {
            uint8_t count = (header[8] > FILES_MAX) ? FILES_MAX : header[8];

            for (uint8_t i = 0; i < count; i++) {
                uint8_t entry[20];

                if (flash_read_raw(FONT_DIRECTORY_ADDRESS + 12 + (i * sizeof(entry)), entry, sizeof(entry))) {
                    read_file(entry);
                }
            }
            state = (font_count > 0) ? PRESENT : ABSENT;
        }
        find_preferred();
    }

    return (state == PRESENT);
}

static void bitmap_cache_clear(void);

void font_cjk_reload(void)
{
    state = NOT_READ;
    bitmap_cache_clear(); // the files may have moved
}

bool font_cjk_has(const char *name)
{
    read_directory();
    for (int i = 0; i < file_count; i++) {
        if (strcmp(files[i].name, name) == 0) {
            return true;
        }
    }
    return false;
}

void font_cjk_prefer(const char *name)
{
    strncpy(preferred_name, name, NAME_SIZE);
    preferred_name[NAME_SIZE] = '\0';
    if (state != NOT_READ) {
        find_preferred();
    }
}

static bool find(const cjk_font_t *f, uint16_t code, font_cjk_glyph_t *glyph)
{
    int32_t low = 0;
    int32_t high = f->count - 1;

    while (low <= high) {
        int32_t mid = (low + high) / 2;
        uint8_t c[2];

        flash_read_raw(f->codes + (mid * 2), c, 2);
        uint16_t mid_code = c[0] | (c[1] << 8);

        if (mid_code == code) {
            uint8_t r[RECORD_SIZE];

            flash_read_raw(f->records + (mid * RECORD_SIZE), r, RECORD_SIZE);
            glyph->bitmap = f->base + (r[0] | (r[1] << 8) | (r[2] << 16));
            glyph->width = r[3];
            glyph->height = r[4];
            glyph->x_offset = (int8_t)r[5];
            glyph->top = (int8_t)r[6];
            glyph->advance = r[7];
            return true;
        }

        if (mid_code < code) {
            low = mid + 1;
        } else {
            high = mid - 1;
        }
    }

    return false;
}

// One font, through the cache
static bool lookup(uint8_t font, uint16_t code, font_cjk_glyph_t *glyph)
{
    cache_entry_t *entry = &cache[(code ^ (font * 5)) % CACHE_SIZE];

    if ((entry->font != font) || (entry->code != code)) {
        entry->code = code;
        entry->font = font;
        entry->found = find(&fonts[font], code, &entry->glyph);
    }

    if (entry->found) {
        *glyph = entry->glyph;
    }

    return entry->found;
}

// The glyph of one size, in any file: the current language's file first (Chinese and Japanese draw the same Han code
// points differently), then the others in the directory's order (a file the CPS adds with the characters the main one
// has only in a smaller size, docs/i18n.en.md)
static bool size_glyph(uint8_t size, uint16_t code, font_cjk_glyph_t *glyph)
{
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < file_count; i++) {
            const font_file_t *f = &files[i];

            if ((pass == 0) != (i == preferred)) {
                continue;
            }
            for (int k = f->first_font; k < (f->first_font + f->font_count); k++) {
                if ((fonts[k].size == size) && lookup((uint8_t)k, code, glyph)) {
                    return true;
                }
            }
        }
    }
    return false;
}

// The next size to try after `after` (0: the first): the sizes up to the limit from the largest down, then the
// larger ones from the smallest up; 0: none left
static uint8_t next_size(uint8_t after, int limit)
{
    uint8_t below = 0; // the largest size under `after` within the limit
    uint8_t above = 0; // the smallest size over the limit, past `after`

    for (int k = 0; k < font_count; k++) {
        uint8_t size = fonts[k].size;

        if (size <= limit) {
            if (((after == 0) || ((after <= limit) && (size < after))) && (size > below)) {
                below = size;
            }
        } else if (((after <= limit) || (size > after)) && ((above == 0) || (size < above))) {
            above = size;
        }
    }
    return (below != 0) ? below : above;
}

bool font_cjk_get_glyph(uint32_t code, uint8_t ascent, font_cjk_glyph_t *glyph)
{
    int limit = ascent + SIZE_OVER_ASCENT;

    if ((code > 0xFFFF) || !read_directory()) {
        return false;
    }

    // The size that suits the built-in font (the largest not over its size), else the next smaller one that has the
    // character (the 24 and 32 px ones have the common characters only, 17 px all), else a larger one
    for (uint8_t size = next_size(0, limit); size != 0; size = next_size(size, limit)) {
        if (size_glyph(size, (uint16_t)code, glyph)) {
            return true;
        }
    }
    return false;
}

#define GLYPH_ROW_MAX 64 // the widest Han glyph drawn (48 px font files and under)

// The bitmap, read from the flash 128 bytes at a time (a 17 px glyph is about 100 - 150 bytes: one or two reads), or
// from the cache of the last glyphs drawn: a screen draws the same text again for each window and each frame, and a
// read of the SPI flash while transmitting is heard as a click on FM (framebuffer.c)
#define BITMAP_CACHE_SLOTS 8
#define BITMAP_CACHE_BYTES 160 // a larger glyph is always read

typedef struct {
    uint32_t address; // of the bitmap in the flash
    uint32_t used;    // when it was last drawn (bitmap_clock): the oldest is taken for the next glyph
    uint16_t length;  // 0: empty
    uint8_t data[BITMAP_CACHE_BYTES];
} bitmap_slot_t;

static bitmap_slot_t bitmap_cache[BITMAP_CACHE_SLOTS];
static uint32_t bitmap_clock;

static void bitmap_cache_clear(void)
{
    for (int32_t i = 0; i < BITMAP_CACHE_SLOTS; i++) {
        bitmap_cache[i].length = 0;
    }
}

typedef struct {
    uint8_t buffer[128];
    uint32_t address;
    uint32_t position;
    const bitmap_slot_t *hit; // the glyph from the cache
    bitmap_slot_t *fill;      // else the slot it is copied into as it is read
    uint32_t taken;           // bytes read so far
} bitmap_reader_t;

static void reader_open(bitmap_reader_t *reader, uint32_t address)
{
    bitmap_slot_t *oldest = &bitmap_cache[0];

    reader->address = address;
    reader->position = sizeof(reader->buffer);
    reader->hit = NULL;
    reader->taken = 0;
    bitmap_clock++;
    for (int32_t i = 0; i < BITMAP_CACHE_SLOTS; i++) {
        bitmap_slot_t *slot = &bitmap_cache[i];

        if ((slot->length != 0) && (slot->address == address)) {
            slot->used = bitmap_clock;
            reader->hit = slot;
            reader->fill = NULL;
            return;
        }
        if ((bitmap_clock - slot->used) > (bitmap_clock - oldest->used)) {
            oldest = slot;
        }
    }
    oldest->length = 0;
    reader->fill = oldest;
}

static uint8_t next_byte(bitmap_reader_t *reader)
{
    uint32_t at = reader->taken++;

    if (reader->hit) {
        return (at < reader->hit->length) ? reader->hit->data[at] : 0;
    }
    if (reader->position >= sizeof(reader->buffer)) {
        flash_read_raw(reader->address, reader->buffer, sizeof(reader->buffer));
        reader->address += sizeof(reader->buffer);
        reader->position = 0;
    }
    uint8_t byte = reader->buffer[reader->position++];

    if (at < BITMAP_CACHE_BYTES) {
        reader->fill->data[at] = byte;
    }
    return byte;
}

// The whole glyph was read: kept when it fits
static void reader_close(bitmap_reader_t *reader, uint32_t address, bool whole)
{
    if (reader->fill && whole && (reader->taken <= BITMAP_CACHE_BYTES)) {
        reader->fill->address = address;
        reader->fill->length = (uint16_t)reader->taken;
        reader->fill->used = bitmap_clock;
    }
}

void font_cjk_draw_glyph(int32_t x, int32_t baseline, const font_cjk_glyph_t *glyph, uint16_t colour)
{
    bitmap_reader_t reader;
    int32_t x0 = x + glyph->x_offset;
    int32_t y = baseline + glyph->top;
    int32_t top = fb_window_top();
    int32_t bottom = fb_window_bottom();
    int32_t width = MIN((int32_t)glyph->width, GLYPH_ROW_MAX);
    uint8_t row[(GLYPH_ROW_MAX + 1) / 2]; // a row's levels, 2 a byte (fb_draw_levels())
    int32_t gx = 0;
    int32_t left = glyph->width * glyph->height; // pixels still to come
    uint8_t token = 0;
    int32_t run = 0;   // pixels left in the token's run
    bool own = false;  // the run's pixels have their own levels (2 a byte), else all empty or all full
    uint8_t packed = 0;
    bool second = false;

    reader_open(&reader, glyph->bitmap);
    memset(row, 0, sizeof(row));
    fb_set_solid_levels(false); // Han glyphs always anti-aliased (font.c sets it again for the next character)
    while (left > 0) {
        uint8_t level;

        if (run == 0) {
            token = next_byte(&reader);
            own = (token & 0x80) != 0;
            run = own ? ((token & 0x7F) + 1) : ((token & 0x3F) + 1);
            second = false;
        }
        if (own) {
            if (!second) {
                packed = next_byte(&reader);
                level = packed >> 4;
            } else {
                level = packed & 0x0F;
            }
            second = !second;
        } else {
            level = (token & 0x40) ? 15 : 0;
        }
        run--;
        left--;
        if ((gx < width) && (level != 0)) {
            row[gx >> 1] |= (gx & 1) ? level : (uint8_t)(level << 4);
        }
        if (++gx == glyph->width) { // the row done: drawn when in the window
            if ((y >= top) && (y < bottom)) {
                fb_draw_levels(x0, y, row, width, 1, colour);
            }
            memset(row, 0, sizeof(row));
            gx = 0;
            y++;
            if (y >= bottom) {
                break; // the rows under the window: not needed
            }
        }
    }
    reader_close(&reader, glyph->bitmap, left == 0);
}

void font_cjk_draw_levels(int32_t x0, int32_t y0, uint32_t bitmap, uint8_t width, uint8_t height, uint16_t colour)
{
    bitmap_reader_t reader;
    uint8_t row[(255 + 1) / 2];
    int32_t stride = (width + 1) / 2;
    int32_t top = fb_window_top();
    int32_t bottom = fb_window_bottom();
    int32_t y = 0;

    reader_open(&reader, bitmap);
    for (; (y < height) && ((y0 + y) < bottom); y++) { // the rows under the window: not needed
        for (int32_t i = 0; i < stride; i++) {
            row[i] = next_byte(&reader);
        }
        if ((y0 + y) >= top) {
            fb_draw_levels(x0, y0 + y, row, width, 1, colour);
        }
    }
    reader_close(&reader, bitmap, y == height);
}

uint16_t font_cjk_gb2312_to_unicode(uint8_t high, uint8_t low)
{
    uint8_t c[2];
    uint32_t table = 0;

    if ((high < 0xA1) || (high > 0xFE) || (low < 0xA1) || (low > 0xFE)) {
        return 0;
    }
    read_directory();
    for (int i = 0; (i < file_count) && (table == 0); i++) {
        table = files[i].gb2312;
    }
    if ((table == 0) || !flash_read_raw(table + (((((high - 0xA1) * 94) + (low - 0xA1))) * 2), c, 2)) {
        return 0;
    }

    return c[0] | (c[1] << 8);
}
