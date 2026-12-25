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

#include <stddef.h>
#include "font.h"
#include "font_cjk.h"
#include "fonts.h"
#include "framebuffer.h"
#include "fwdata.h"
#include "hw.h"

uint32_t font_utf8_next(const char **text)
{
    const uint8_t *p = (const uint8_t *)*text;
    uint32_t code = *p;
    int extra = 0;

    if (code == 0) {
        return 0;
    }

    if ((code & 0xE0) == 0xC0) {
        code &= 0x1F;
        extra = 1;
    } else if ((code & 0xF0) == 0xE0) {
        code &= 0x0F;
        extra = 2;
    } else if ((code & 0xF8) == 0xF0) {
        code &= 0x07;
        extra = 3;
    }

    p++;
    for (int i = 0; i < extra; i++) {
        if ((*p & 0xC0) != 0x80) {
            // not UTF-8: return the first byte as it is
            code = *(const uint8_t *)*text;
            p = (const uint8_t *)*text + 1;
            break;
        }
        code = (code << 6) | (*p & 0x3F);
        p++;
    }

    *text = (const char *)p;
    return code;
}

static const font_glyph_t *get_glyph(const font_t *font, uint32_t code)
{
    const font_glyph_t *glyph;

    if ((code >= font->first) && (code < (font->first + font->count))) {
        glyph = &font->glyphs[code - font->first];
    } else if ((code >= font->more_first) && (code < (font->more_first + font->more_count))) {
        glyph = &font->more[code - font->more_first];
    } else {
        return NULL;
    }

    // an accented letter without the firmware data: not there (a font file's, else '?')
    if ((glyph->offset == FONT_GLYPH_NONE) || ((glyph->offset & FONT_GLYPH_EXT) && !fwdata_ok())) {
        return NULL;
    }
    return glyph;
}

bool font_has_char(const font_t *font, uint32_t code)
{
    font_cjk_glyph_t ext;

    return ((get_glyph(font, code) != NULL) || ((code >= 0x80) && font_cjk_get_glyph(code, font->ascent, &ext)));
}

bool font_has_text(const font_t *font, const char *text)
{
    uint32_t code;

    while ((code = font_utf8_next(&text)) != 0) {
        if (!font_has_char(font, code)) {
            return false;
        }
    }
    return true;
}

// A font file's glyph is of the font's size when its advance is about the font's ascent + 2 (font_cjk.c
// SIZE_OVER_ASCENT): 44 px bold has none of its own size (its Chinese would be the 32 px glyphs)
bool font_has_text_sized(const font_t *font, const char *text)
{
    uint32_t code;
    font_cjk_glyph_t ext;

    while ((code = font_utf8_next(&text)) != 0) {
        if (get_glyph(font, code) != NULL) {
            continue;
        }
        if ((code < 0x80) || !font_cjk_get_glyph(code, font->ascent, &ext) || ((ext.advance + 2) < font->ascent)) {
            return false;
        }
    }
    return true;
}

// Advance of a character: from the font, else from the Chinese font in the SPI flash; 0 when neither has it
static int32_t char_advance(const font_t *font, uint32_t code)
{
    const font_glyph_t *glyph = get_glyph(font, code);
    font_cjk_glyph_t ext;

    if (glyph) {
        return glyph->advance;
    }

    if ((code >= 0x80) && font_cjk_get_glyph(code, font->ascent, &ext)) {
        return ext.advance;
    }

    return 0;
}

int32_t font_text_width(const font_t *font, const char *text)
{
    int32_t width = 0;
    uint32_t code;

    while ((code = font_utf8_next(&text)) != 0) {
        int32_t advance = char_advance(font, code);

        width += ((advance != 0) ? advance : char_advance(font, '?'));
    }

    return width;
}

// A character as a drawing call (fb_hash_rect()): where, which glyph (a built-in one's offset, a Han glyph's address
// in the SPI flash: the language picks which font's), the font and the colour
static uint32_t char_key(int32_t x, int32_t y, uint32_t glyph, const font_t *font, uint16_t colour)
{
    return fb_hash_key(FB_KEY_CHAR, x, y, (int32_t)glyph, (int32_t)(uintptr_t)font, colour);
}

// Fonts under this line height (12 - 22 px) are drawn without anti-aliasing: grey edges blur small text on this
// screen; the large ones (32 px and up) keep it
#define SOLID_BELOW_LINE_HEIGHT 30

int32_t RAM_CODE font_draw_char(int32_t x, int32_t y, uint32_t code, const font_t *font, uint16_t colour)
{
    const font_glyph_t *glyph = get_glyph(font, code);

    fb_set_solid_levels((font->line_height < SOLID_BELOW_LINE_HEIGHT) && (font != &font_atkinson15));

    if (glyph == NULL) {
        font_cjk_glyph_t ext;

        if ((code >= 0x80) && font_cjk_get_glyph(code, font->ascent, &ext)) {
            int32_t x0 = x + ext.x_offset;
            int32_t top = y + font->ascent + ext.top;

            // the glyph's bitmap is read from the data flash and unpacked: only when it is in the window drawn
            // (framebuffer.h); while finding what changed, the character itself is enough
            if (fb_hashing()) {
                fb_hash_rect(x0, top, x0 + ext.width, top + ext.height, char_key(x, y, ext.bitmap, font, colour));
            } else if (fb_window_hits(x0, top, x0 + ext.width, top + ext.height)) {
                font_cjk_draw_glyph(x, y + font->ascent, &ext, colour);
            }
            return ext.advance;
        }
        return 0;
    }

    int32_t x0 = x + glyph->x_offset;
    int32_t y0 = y + glyph->y_offset;

    if (fb_hashing()) {
        fb_hash_rect(x0, y0, x0 + glyph->width, y0 + glyph->height, char_key(x, y, glyph->offset, font, colour));
    } else if (!(glyph->offset & FONT_GLYPH_EXT)) {
        fb_draw_levels(x0, y0, &font->bitmap[glyph->offset], glyph->width, glyph->height, colour);
    } else if (fb_window_hits(x0, y0, x0 + glyph->width, y0 + glyph->height)) { // read from the data flash
        font_cjk_draw_levels(x0, y0, font->ext + (glyph->offset & ~FONT_GLYPH_EXT), glyph->width, glyph->height,
                             colour);
    }

    return glyph->advance;
}

int32_t font_draw_text(int32_t x, int32_t y, const char *text, const font_t *font, font_align_t align, uint16_t colour)
{
    uint32_t code;

    if (align == FONT_ALIGN_CENTER) {
        x -= (font_text_width(font, text) / 2);
    } else if (align == FONT_ALIGN_RIGHT) {
        x -= font_text_width(font, text);
    }

    // a line not in the window drawn (framebuffer.h): only where it ends (a glyph may reach a little over its line)
    if ((y >= fb_window_bottom()) || ((y + font->line_height + 4) <= fb_window_top())) {
        return x + font_text_width(font, text);
    }

    while ((code = font_utf8_next(&text)) != 0) {
        int32_t advance = font_draw_char(x, y, code, font, colour);

        if (advance == 0) {
            advance = font_draw_char(x, y, '?', font, colour);
        }

        x += advance;
    }

    return x;
}
