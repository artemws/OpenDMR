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

#ifndef DM32_FONT_CJK_H
#define DM32_FONT_CJK_H

#include <stdbool.h>
#include <stdint.h>

// The font files the CPS writes to the external flash (docs/i18n.en.md, tools/fonts/mkfont_pack.py has the layout):
// the glyphs that are not in the built-in fonts are drawn from them. A directory sector, then the files; raw 25Q128
// addresses, after the language slots (language.h), below the OpenGD77 window and free in the stock layout too.
#define FONT_DIRECTORY_ADDRESS 0x2A0000
#define FONT_FLASH_ADDRESS     0x2A1000
#define FONT_FLASH_END         0x68C000 // to the debug area (rx_capture.h RX_CAPTURE_BASE): 3.92 MB of fonts

typedef struct {
    uint32_t bitmap; // flash address of the compressed bitmap
    uint8_t width;   // ink box
    uint8_t height;
    int8_t x_offset; // ink box from the pen position
    int8_t top;      // top of the ink box from the baseline (negative: above)
    uint8_t advance;
} font_cjk_glyph_t;

// Glyph of code for a built-in font with that ascent: the largest size not over the font's (32 px for the 32 px bold
// names, 24 px for 24 px, 20 px for the 20 and 22 px text, 17 px for the smaller), else the next smaller size that
// has it (the larger sizes have the common characters only), else a larger one; the preferred file first in a size
bool font_cjk_get_glyph(uint32_t code, uint8_t ascent, font_cjk_glyph_t *glyph);
// Draws it with its baseline at y (LCD pixels)
void font_cjk_draw_glyph(int32_t x, int32_t baseline, const font_cjk_glyph_t *glyph, uint16_t colour);
// A built-in font's glyph whose bitmap is in the data flash (font.h FONT_GLYPH_EXT: 4 bit levels, 2 a byte, not
// compressed), at its ink box's top left, the rows in the window drawn; through the same cache as the Han glyphs
void font_cjk_draw_levels(int32_t x0, int32_t y0, uint32_t bitmap, uint8_t width, uint8_t height, uint16_t colour);
// Unicode of a GB2312 character (names in the codeplug), 0 when unknown or without a font file with the table
uint16_t font_cjk_gb2312_to_unicode(uint8_t high, uint8_t low);
bool font_cjk_has(const char *name);     // that font file is installed
void font_cjk_prefer(const char *name);  // its glyphs first (the current language's font; "": none)
void font_cjk_reload(void);              // the CPS wrote the fonts: the directory is read again

#endif /* DM32_FONT_CJK_H */
