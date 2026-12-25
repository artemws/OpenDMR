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

#include <string.h>
#include <stdio.h>
#include "widgets.h"
#include "draw.h"
#include "fonts.h"
#include "util.h"
#include "paint.h"
#include "text.h"
#include "extra_options.h"

// Lists of docs/ui-design.md (5.6), flat (#menu redesign, after Ferrite): rows of a number (1, 2 ...: the digit
// keys jump to them), a name and a value on the right in the dim colour (On / Off as a switch), the selected row filled
// with the accent colour, faint lines between the others. Their title and hint bar: bars.c
#define ROW_X        (WIDGET_SAFE + 6) // the text in a row without a number (two-line rows)
#define NUMBER_W     26                // the number's column
#define NAME_X       30                // the name after the number's column
#define ROW_RIGHT    (FB_WIDTH - 8)
#define TILE_WIDTH   26
#define TILE_HEIGHT  24
#define TILE_RADIUS  WIDGET_CORNER
#define TILE_GAP     10 // after the tile
#define LEVEL_W      56 // the percentage's bar
#define LEVEL_H      4

// A row's box: the selected one filled with the accent colour across the screen, else the background and a faint
// line along its bottom from the text (line: false for the last row on the screen)
static void draw_row_box(int32_t y, int32_t h, bool selected, int32_t line_x, bool line)
{
    draw_fill_rect(0, y, FB_WIDTH, h, selected ? THEME_COLOUR_ACCENT : THEME_COLOUR_BACKGROUND);
    if (!selected && line) {
        separator_draw(line_x, y + h - 1, FB_WIDTH - line_x);
    }
}

// The icon on its tile at x, centred on a row of height h from y; returns the text's x after it
static int32_t draw_tile(int32_t x, int32_t y, int32_t h, icons_id_t icon)
{
    return tile_draw(x, y + ((h - TILE_HEIGHT) / 2), TILE_WIDTH, TILE_HEIGHT, TILE_RADIUS, icon) + TILE_GAP;
}

// A value that is a percentage ("80%"): its number, 0 - 100; -1 another value
static int percentage(const char *value)
{
    int n = 0;
    const char *c = value;

    if (!value || !*value) {
        return -1;
    }
    for (; (*c >= '0') && (*c <= '9'); c++) {
        n = (n * 10) + (*c - '0');
        if (n > 100) {
            return -1;
        }
    }
    return ((c != value) && (c[0] == '%') && (c[1] == '\0')) ? n : -1;
}

// Bytes of the UTF-8 character starting with c
static int32_t utf8_length(uint8_t c)
{
    return (((c & 0x80) == 0) ? 1 : (((c & 0xE0) == 0xC0) ? 2 : (((c & 0xF0) == 0xE0) ? 3 : 4)));
}

// At most len bytes of src, and at most size - 1
static void copy_text(char *dst, int32_t size, const char *src, int32_t len)
{
    len = MIN(len, (size - 1));
    memcpy(dst, src, len);
    dst[len] = 0;
}

// The text cut (whole characters) to fit in width pixels
static const char *fit_text(char *buffer, int32_t size, const char *text, const font_t *font, int32_t width)
{
    int32_t len;

    if (font_text_width(font, text) <= width) {
        return text;
    }

    copy_text(buffer, size, text, strlen(text));
    len = strlen(buffer);

    while ((len > 0) && (font_text_width(font, buffer) > width)) {
        do {
            len--;
        } while ((len > 0) && ((buffer[len] & 0xC0) == 0x80));
        buffer[len] = 0;
    }

    return buffer;
}

// Value right aligned at x, with the text entry cursor (an underline) if any
static void draw_value(int32_t x, int32_t y, const list_view_row_t *data, const font_t *font, theme_colour_t colour,
                       theme_colour_t cursor_colour)
{
    char part[48];
    int32_t len, index, before, char_width, total;

    if (data->cursor <= 0) {
        draw_text(x, y, data->value, font, FONT_ALIGN_RIGHT, colour);
        return;
    }

    len = strlen(data->value);
    index = MIN(data->cursor - 1, len);

    copy_text(part, sizeof(part), data->value, index);
    before = font_text_width(font, part);

    if (index < len) {
        copy_text(part, sizeof(part), &data->value[index], MIN(utf8_length(data->value[index]), (len - index)));
        char_width = font_text_width(font, part);
        total = font_text_width(font, data->value);
    } else {
        // after the text: room for one more character
        char_width = font_text_width(font, "0");
        total = font_text_width(font, data->value) + char_width;
    }

    x -= total;
    draw_text(x, y, data->value, font, FONT_ALIGN_LEFT, colour);
    draw_fill_rect(x + before, y + font->line_height - 1, MAX(char_width, 4), 2, cursor_colour);
}

// The width of a value as draw_value() draws it (with room for the cursor after the text)
static int32_t value_width(const list_view_row_t *data, const font_t *font)
{
    int32_t width = font_text_width(font, data->value);

    if ((data->cursor > 0) && ((data->cursor - 1) >= (int32_t)strlen(data->value))) {
        width += font_text_width(font, "0");
    }
    return width;
}

#define NAME_GAP      8 // at least between the name and the value
#define SWATCH_WIDTH  28
#define SWATCH_HEIGHT 18
#define SWATCH_X      (ROW_RIGHT - SWATCH_WIDTH)

// The menus' font size (widgets.h): fewer, taller rows of a larger font, the same screenful from LIST_VIEW_TOP
// to the hint bar (9 x 28 = 7 x 36 = 252 px)
int32_t list_view_rows_shown(void)
{
    return (extra_options_font_size() == EXTRA_OPTION_FONT_SIZE_LARGE) ? 7 : LIST_VIEW_ROWS;
}

int32_t list_view_row_height_shown(void)
{
    return (extra_options_font_size() == EXTRA_OPTION_FONT_SIZE_LARGE) ? 36 : LIST_VIEW_ROW_HEIGHT;
}

const font_t *list_view_font_shown(void)
{
    return (extra_options_font_size() == EXTRA_OPTION_FONT_SIZE_LARGE) ? &font_roboto20 : &font_roboto17;
}

const font_t *list_view_small_font_shown(void)
{
    return (extra_options_font_size() == EXTRA_OPTION_FONT_SIZE_LARGE) ? &font_roboto17 : &font_roboto14;
}

static void draw_row_at_sized(int32_t y, int32_t h, const font_t *font, const font_t *small_font,
                              const list_view_row_t *data, bool separator);

void list_view_draw_row(int32_t row, const list_view_row_t *data)
{
    if ((row >= 0) && (row < LIST_VIEW_ROWS)) {
        list_view_draw_row_at(LIST_VIEW_TOP + (row * LIST_VIEW_ROW_HEIGHT), data, row < (LIST_VIEW_ROWS - 1));
    }
}

void list_view_draw_row_shown(int32_t row, const list_view_row_t *data)
{
    int32_t rows = list_view_rows_shown();
    int32_t height = list_view_row_height_shown();

    if ((row >= 0) && (row < rows)) {
        // the row's own draw (below) at the chosen size: a private copy of the call with the size's font and height
        draw_row_at_sized(LIST_VIEW_TOP + (row * height), height, list_view_font_shown(), list_view_small_font_shown(),
                          data, row < (rows - 1));
    }
}

void list_view_draw_row_at(int32_t y, const list_view_row_t *data, bool separator)
{
    draw_row_at_sized(y, LIST_VIEW_ROW_HEIGHT, &font_roboto17, &font_roboto14, data, separator);
}

// A row at y of height h in font (small_font one size smaller, for what does not fit): the box and every part of
// the row centred on h
static void draw_row_at_sized(int32_t y, int32_t h, const font_t *font, const font_t *small_font,
                              const list_view_row_t *data, bool separator)
{
    int32_t text_y = y + ((h - font->line_height) / 2);
    int32_t x = NAME_X;
    theme_colour_t name_colour = data->selected ? THEME_COLOUR_ON_ACCENT
                                                : (data->dimmed ? THEME_COLOUR_TEXT_DIM : THEME_COLOUR_TEXT);
    theme_colour_t value_colour = data->selected ? THEME_COLOUR_ON_ACCENT : THEME_COLOUR_TEXT_DIM;
    int on = (data->is_bool && (data->cursor <= 0)) ? switch_value(data->value) : -1; // a bool: a switch

    draw_row_box(y, h, data->selected, NAME_X, separator);

    if (data->number > 0) {
        char digit[4];

        snprintf(digit, sizeof(digit), "%u", (unsigned)data->number);
        draw_text(NUMBER_W / 2, y + ((h - small_font->line_height) / 2), digit, small_font, FONT_ALIGN_CENTER,
                  data->selected ? THEME_COLOUR_ON_ACCENT : THEME_COLOUR_TEXT_DIM);
    }

    // the value first, the name in what is left: a long value (a key combination) a size smaller, then the name too,
    // then the name cut
    int32_t right = ROW_RIGHT - (data->swatch ? (SWATCH_WIDTH + 8) : 0);
    int32_t name_right = right;
    const font_t *name_font = font;

    if (on >= 0) {
        name_right = switch_draw(right, y + ((h - SWITCH_HEIGHT) / 2), (on == 1)) - NAME_GAP;
    } else if (data->value) {
        const font_t *value_font = (data->small_value ? small_font : font);
        int level = (data->cursor <= 0) ? percentage(data->value) : -1;
        int32_t name_width = (data->name ? font_text_width(font, data->name) : 0);
        int32_t width = value_width(data, value_font);

        if ((x + name_width + NAME_GAP + width) > right) {
            value_font = small_font;
            width = value_width(data, value_font);
            if ((x + name_width + NAME_GAP + width) > right) {
                name_font = small_font;
            }
        }
        draw_value(right, text_y + (font->ascent - value_font->ascent), data, value_font, value_colour,
                   data->selected ? THEME_COLOUR_ON_ACCENT : THEME_COLOUR_ACCENT);
        name_right = right - width - NAME_GAP;
        // a percentage: in a room as wide as "100%", its bar before it at the same place on every row
        int32_t bx = right - font_text_width(value_font, "100%") - NAME_GAP - LEVEL_W;

        if ((level >= 0) && ((bx - NAME_GAP) > x)) {
            int32_t by = y + ((h - LEVEL_H) / 2);

            level_bar_draw(bx, by, LEVEL_W, LEVEL_H, level, value_colour);
            name_right = bx - NAME_GAP;
        }
    }

    if (data->name) {
        char buffer[64];

        draw_text(x, text_y + (font->ascent - name_font->ascent),
                  fit_text(buffer, sizeof(buffer), data->name, name_font, name_right - x), name_font, FONT_ALIGN_LEFT,
                  name_colour);
    }

    if (data->swatch) {
        // the frame, filled later (list_view_fill_swatch())
        int32_t sy = y + ((h - SWATCH_HEIGHT) / 2);
        theme_colour_t frame = data->selected ? THEME_COLOUR_ON_ACCENT : THEME_COLOUR_TEXT_LABEL;

        draw_fill_rect(SWATCH_X, sy, SWATCH_WIDTH, 1, frame);
        draw_fill_rect(SWATCH_X, sy + SWATCH_HEIGHT - 1, SWATCH_WIDTH, 1, frame);
        draw_fill_rect(SWATCH_X, sy, 1, SWATCH_HEIGHT, frame);
        draw_fill_rect(SWATCH_X + SWATCH_WIDTH - 1, sy, 1, SWATCH_HEIGHT, frame);
    }
}

void list_view_fill_swatch(int32_t row, uint16_t colour)
{
    int32_t sy = LIST_VIEW_TOP + (row * LIST_VIEW_ROW_HEIGHT) + ((LIST_VIEW_ROW_HEIGHT - SWATCH_HEIGHT) / 2);

    if ((row >= 0) && (row < LIST_VIEW_ROWS)) {
        fb_fill(SWATCH_X + 1, sy + 1, SWATCH_X + SWATCH_WIDTH - 1, sy + SWATCH_HEIGHT - 1, colour);
    }
}

void list_view_draw_row2(int32_t y, const list_view_row_t *data)
{
    const font_t *font = &font_roboto17;
    const font_t *sub_font = &font_roboto14;
    const int32_t name_y = y + 3;
    const int32_t sub_y = name_y + font->line_height;
    int32_t x = ROW_X;
    int32_t right = ROW_RIGHT;
    char buffer[64];

    draw_row_box(y, LIST_VIEW_ROW2_HEIGHT, data->selected,
                 ((data->icon < ICONS_COUNT) ? (ROW_X + TILE_WIDTH + TILE_GAP) : ROW_X),
                 ((y + LIST_VIEW_ROW2_HEIGHT) < WIDGET_BOTTOM_BAR_TOP - 4));

    if (data->icon < ICONS_COUNT) {
        x = draw_tile(x, y, LIST_VIEW_ROW2_HEIGHT, data->icon);
    }

    if (data->value) {
        draw_text(right, y + ((LIST_VIEW_ROW2_HEIGHT - font->line_height) / 2), data->value, font, FONT_ALIGN_RIGHT,
                  data->selected ? THEME_COLOUR_ON_ACCENT : THEME_COLOUR_TEXT_LABEL);
        right -= font_text_width(font, data->value) + 8;
    }

    if (data->name) {
        draw_text(x, name_y, fit_text(buffer, sizeof(buffer), data->name, font, right - x), font, FONT_ALIGN_LEFT,
                  (data->selected ? THEME_COLOUR_ON_ACCENT
                                  : (data->dimmed ? THEME_COLOUR_TEXT_DIM : THEME_COLOUR_TEXT)));
    }

    if (data->sub) {
        draw_text(x, sub_y, fit_text(buffer, sizeof(buffer), data->sub, sub_font, right - x), sub_font, FONT_ALIGN_LEFT,
                  data->selected ? THEME_COLOUR_ON_ACCENT : THEME_COLOUR_TEXT_LABEL);
    }
}

void list_view_draw_text(const char *line1, const char *line2, theme_colour_t colour)
{
    const font_t *font = &font_roboto20;
    const int32_t y = WIDGET_MAIN_TOP + 18;

    if (line1) {
        draw_text(ROW_X, y, line1, font, FONT_ALIGN_LEFT, colour);
    }

    if (line2) {
        draw_text(ROW_X, y + font->line_height + 8, line2, font, FONT_ALIGN_LEFT, colour);
    }
}
