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
 * OpenDMR, widget: a grid of tiles (widgets.h): GRID_VIEW_COLUMNS tiles a row, GRID_VIEW_ROWS rows shown, each a label
 * (dim) over a value on the face of the home screen's cards; the selected one tinted toward the accent colour in an
 * accent frame, its label in the accent colour with the knob's mark after it (the knob changes it). Up and down marks
 * under the tiles when there are more rows. The channel grid (channel_grid.c) is made of it.
 */

#include <string.h>
#include "widgets.h"
#include "draw.h"
#include "fonts.h"
#include "paint.h"

// A tile 76 px wide holds four Chinese characters (17 px, 68 px) between its paddings
#define GAP      3
#define LEFT     GRID_VIEW_LEFT
#define TILE_W   ((GRID_VIEW_WIDTH - ((GRID_VIEW_COLUMNS - 1) * GAP)) / GRID_VIEW_COLUMNS)
#define FRAME    2
#define PAD      4
#define TINT     36 // of 256: the selected tile's face toward the accent colour

int grid_view_first_row(int first, int row, int rows)
{
    first = (row < first) ? row : first;
    first = (row >= (first + GRID_VIEW_ROWS)) ? (row - GRID_VIEW_ROWS + 1) : first;
    first = (first > (rows - GRID_VIEW_ROWS)) ? (rows - GRID_VIEW_ROWS) : first;
    return (first < 0) ? 0 : first;
}

// The knob's mark: a small ring with a notch at its top, 9 px
static void draw_knob_mark(int32_t x, int32_t y, theme_colour_t colour)
{
    draw_ring(x + 4, y + 4, 4 * 4, 5, colour);
    draw_fill_rect(x + 3, y, 2, 3, colour);
}

void grid_view_place(int32_t top, int row, int column, int span, int32_t *x, int32_t *y, int32_t *w)
{
    *x = LEFT + (column * (TILE_W + GAP));
    *y = top + (row * (GRID_VIEW_TILE_HEIGHT + GAP));
    *w = (span * TILE_W) + ((span - 1) * GAP);
}

void grid_view_draw_box(int32_t x, int32_t y, int32_t w, int32_t h, bool selected)
{
    uint16_t accent = theme_colour(THEME_COLOUR_ACCENT);

    if (!selected) { // a thin frame in the line colour: every tile's edge seen, the faint face alone hid them
        paint_round_rect(x, y, w, h, WIDGET_CORNER, theme_colour(THEME_COLOUR_LINE), FB_ALPHA_OPAQUE);
        paint_round_rect(x + 1, y + 1, w - 2, h - 2, WIDGET_CORNER - 1, theme_card(), FB_ALPHA_OPAQUE);
        return;
    }
    paint_round_rect(x, y, w, h, WIDGET_CORNER + 1, accent, FB_ALPHA_OPAQUE);
    paint_round_rect(x + FRAME, y + FRAME, w - (2 * FRAME), h - (2 * FRAME), WIDGET_CORNER - 1,
                     paint_mix(theme_card(), accent, TINT), FB_ALPHA_OPAQUE);
}

// A tile's text: Atkinson Hyperlegible 15 px, anti-aliased, when it has its characters (Latin), else Roboto 17 px
// (its Cyrillic, #710; Han from the font file at 17 px, the smallest)
static const font_t *tile_font(const char *text)
{
    for (const uint8_t *c = (const uint8_t *)text; c && *c; c++) {
        if (*c >= 0xC6) { // a UTF-8 lead byte past U+017F: not in the font
            return &font_roboto17;
        }
    }
    return &font_atkinson15;
}

void grid_view_draw_cell(int32_t x, int32_t y, int32_t w, const grid_view_cell_t *cell)
{
    theme_colour_t label_colour = cell->selected ? THEME_COLOUR_ACCENT : THEME_COLOUR_TEXT_DIM;
    theme_colour_t value_colour = cell->dimmed ? THEME_COLOUR_TEXT_DIM : THEME_COLOUR_TEXT;
    const font_t *label_font = tile_font(cell->label);
    const font_t *value_font = tile_font(cell->value);
    int32_t room = w - (2 * PAD);
    int on = cell->is_bool ? switch_value(cell->value) : -1;

    if (!fb_window_rows(y, y + GRID_VIEW_TILE_HEIGHT)) {
        return;
    }
    grid_view_draw_box(x, y, w, GRID_VIEW_TILE_HEIGHT, cell->selected);

    if (cell->label) {
        draw_text_fitted(x + PAD, y + PAD, cell->label, label_font, room, label_colour);
        int32_t after = x + PAD + font_text_width(label_font, cell->label) + 4;

        if (cell->selected && ((after + 9) <= (x + w - PAD))) {
            draw_knob_mark(after, y + PAD + 5, THEME_COLOUR_ACCENT);
        }
    }
    if (cell->is_action) { // a chevron after the value: the menu key does it
        room -= font_text_width(value_font, " >");
    }
    if (cell->value && (font_text_width(value_font, cell->value) > room)) {
        value_font = &font_roboto14; // a long value a size smaller before it is cut
    }
    int32_t value_y = y + GRID_VIEW_TILE_HEIGHT - PAD - value_font->line_height;

    if (on >= 0) {
        (void)switch_draw(x + PAD + SWITCH_WIDTH, y + GRID_VIEW_TILE_HEIGHT - PAD - SWITCH_HEIGHT, (on == 1));
    } else if (cell->value) {
        int32_t width = font_text_width(value_font, cell->value);
        int32_t end = x + PAD + ((width < room) ? width : room);

        draw_text_fitted(x + PAD, value_y, cell->value, value_font, room, value_colour);

        if (cell->is_action) {
            draw_text(end, value_y, " >", value_font, FONT_ALIGN_LEFT, value_colour);
        }
    }
}

// A triangle, its base 13 px wide, 7 rows high, pointing up or down, its top row at y
static void draw_triangle(int32_t cx, int32_t y, bool down, theme_colour_t colour)
{
    for (int32_t i = 0; i < 7; i++) {
        int32_t half = down ? (6 - i) : i;

        draw_fill_rect(cx - half, y + i, (2 * half) + 1, 1, colour);
    }
}

void grid_view_draw_scroll(int32_t top, int first_row, int rows)
{
    // Under the grid's middle (not on the screen's edge: some radios' cases cover its last pixels): up and down
    // triangles, each lit when there are rows that way
    int32_t y = top + (GRID_VIEW_ROWS * GRID_VIEW_TILE_HEIGHT) + ((GRID_VIEW_ROWS - 1) * GAP) + 2;
    int32_t cx = LEFT + (GRID_VIEW_WIDTH / 2);

    if ((rows <= GRID_VIEW_ROWS) || !fb_window_rows(y, y + 7)) {
        return;
    }
    draw_triangle(cx - 10, y, false, (first_row > 0) ? THEME_COLOUR_ACCENT : THEME_COLOUR_LINE);
    draw_triangle(cx + 10, y, true, ((first_row + GRID_VIEW_ROWS) < rows) ? THEME_COLOUR_ACCENT : THEME_COLOUR_LINE);
}
