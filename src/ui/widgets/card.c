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
 * OpenDMR, widgets: cards, chips and the modes' colours of the true colour style (widgets.h).
 */

#include <math.h>
#include <string.h>
#include "codeplug.h"
#include "paint.h"
#include "widgets.h"
#include "fonts.h"
#include "util.h"
#include "draw.h"
#include "text.h"
#include "extra_options.h"

#define CHIP_PADDING 9
#define CHIP_RADIUS  WIDGET_CORNER
#define CHIP_GAP     6
#define CHIP_TINT    3 // of FB_ALPHA_OPAQUE: the chip's box, a tint of its colour
#define TILE_TINT    4 // of FB_ALPHA_OPAQUE: a list icon's tile, a tint of the icon's colour
#define CARD_FRAME_STRENGTH 150 // of 256: a framed card's frame, from the card's face toward its colour

#define BANNER_X      6
#define BANNER_ABOVE  4 // the banner's foot this far above the bottom bar (its soft key labels left whole)
#define BANNER_PAD    8
#define BANNER_BADGE  32
#define BANNER_GAP    8
#define BANNER_FACE   0xFFFFFF // white on every theme, as the notice
#define BANNER_INK    0x1C1C1E
#define BANNER_DIM    0x6E6E73
#define BANNER_BLUE   0x0A84FF
#define BANNER_SHADOW_ALPHA 5
#define BANNER_MARK_W 14 // the menu key's mark: three bars, as on the hint bar

bool widgets_classic(void)
{
    return extra_option(EXTRA_OPTION_STYLE_CLASSIC);
}

void card_draw(int32_t y0, int32_t y1, int32_t radius, bool has_edge, uint16_t edge)
{
    card_box_draw(WIDGET_SAFE, y0, FB_WIDTH - (2 * WIDGET_SAFE), y1 - y0, radius, has_edge, edge);
}

void card_box_draw(int32_t x, int32_t y, int32_t w, int32_t h, int32_t radius, bool has_edge, uint16_t edge)
{
    paint_round_rect(x, y, w, h, radius, theme_card(), FB_ALPHA_OPAQUE);
    if (has_edge) {
        paint_round_rect_cols(x, y, w, h, radius, edge, FB_ALPHA_OPAQUE, 0, x + CARD_EDGE);
    }
}

// text cut to fit max_w pixels (on a whole UTF-8 character) into out
static const char *fit(const char *text, const font_t *font, int32_t max_w, char *out, size_t size)
{
    size_t n = strlen(text);

    n = (n < size) ? n : (size - 1);
    memcpy(out, text, n);
    out[n] = 0;
    while ((n > 0) && (font_text_width(font, out) > max_w)) {
        do {
            n--;
        } while ((n > 0) && (((uint8_t)out[n] & 0xC0) == 0x80));
        out[n] = 0;
    }
    return out;
}

// a map pin, white, centred on (cx, cy): a round head with a hole, its point down
static void map_pin(int32_t cx, int32_t cy)
{
    uint16_t white = paint_rgb(0xFFFFFF);

    paint_round_rect(cx - 7, cy - 10, 14, 14, 7, white, FB_ALPHA_OPAQUE);
    for (int32_t y = 0; y < 8; y++) { // the point: narrower down to a pixel
        int32_t half = 6 - ((y * 6) / 7);

        fb_fill(cx - half, cy + y, cx + half + 1, cy + y + 1, white);
    }
    paint_round_rect(cx - 3, cy - 6, 6, 6, 3, paint_rgb(BANNER_BLUE), FB_ALPHA_OPAQUE);
}

void card_banner_draw(const char *title, const char *right, const char *line, bool menu)
{
    const font_t *title_font = &font_roboto17_bold;
    const font_t *right_font = &font_roboto17;
    const font_t *line_font = &font_roboto14;
    int32_t w = FB_WIDTH - (2 * BANNER_X);
    int32_t h = (2 * BANNER_PAD) + title_font->line_height + 2 + line_font->line_height;
    int32_t text_x = BANNER_X + BANNER_PAD + BANNER_BADGE + BANNER_GAP;
    int32_t text_w = (BANNER_X + w - BANNER_PAD) - text_x;
    int32_t right_w = (right && right[0]) ? font_text_width(right_font, right) : 0;
    int32_t top = WIDGET_BOTTOM_BAR_TOP - BANNER_ABOVE - h; // over the lower part of the screen
    char cut[64];

    if (!theme_dark()) { // the shadow
        paint_round_rect(BANNER_X + 1, top + 3, w, h, WIDGET_CORNER, theme_colour(THEME_COLOUR_TEXT_DIM),
                         BANNER_SHADOW_ALPHA);
    }
    paint_round_rect(BANNER_X, top, w, h, WIDGET_CORNER, paint_rgb(BANNER_FACE), FB_ALPHA_OPAQUE);
    paint_round_rect(BANNER_X + BANNER_PAD, top + ((h - BANNER_BADGE) / 2), BANNER_BADGE, BANNER_BADGE,
                     BANNER_BADGE / 2, paint_rgb(BANNER_BLUE), FB_ALPHA_OPAQUE);
    map_pin(BANNER_X + BANNER_PAD + (BANNER_BADGE / 2), top + (h / 2) + 1);

    int32_t y = top + BANNER_PAD;

    if (right_w) {
        font_draw_text(text_x + text_w - right_w, y + (title_font->ascent - right_font->ascent), right, right_font,
                       FONT_ALIGN_LEFT, paint_rgb(BANNER_BLUE));
        right_w += BANNER_GAP;
    }
    font_draw_text(text_x, y, fit(title, title_font, text_w - right_w, cut, sizeof(cut)), title_font, FONT_ALIGN_LEFT,
                   paint_rgb(BANNER_INK));
    y += title_font->line_height + 2;
    if (menu) {
        int32_t cy = y + (line_font->line_height / 2);

        for (int32_t i = -1; i <= 1; i++) {
            paint_round_rect(text_x + text_w - BANNER_MARK_W, cy - 1 + (i * 4), BANNER_MARK_W, 2, 0,
                             paint_rgb(BANNER_DIM), FB_ALPHA_OPAQUE);
        }
        text_w -= BANNER_MARK_W + BANNER_GAP;
    }
    if (line && line[0]) {
        font_draw_text(text_x, y, fit(line, line_font, text_w, cut, sizeof(cut)), line_font, FONT_ALIGN_LEFT,
                       paint_rgb(BANNER_DIM));
    }
}

#define COMPASS_R     30 // the ring's radius
#define COMPASS_BLUE  0x2F80ED // the APRS icon's
#define NOTE_PAD      10

// a triangle filled (rows from top to bottom, each between the two edges it crosses)
static void fill_triangle(int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t x2, int32_t y2, uint16_t colour)
{
    int32_t top = (y0 < y1) ? ((y0 < y2) ? y0 : y2) : ((y1 < y2) ? y1 : y2);
    int32_t bottom = (y0 > y1) ? ((y0 > y2) ? y0 : y2) : ((y1 > y2) ? y1 : y2);
    const int32_t xs[3] = {x0, x1, x2};
    const int32_t ys[3] = {y0, y1, y2};

    for (int32_t y = top; y <= bottom; y++) {
        int32_t left = INT32_MAX;
        int32_t right = INT32_MIN;

        for (int e = 0; e < 3; e++) {
            int32_t ax = xs[e], ay = ys[e], bx = xs[(e + 1) % 3], by = ys[(e + 1) % 3];

            if ((y < ((ay < by) ? ay : by)) || (y > ((ay > by) ? ay : by))) {
                continue;
            }
            int32_t x = (ay == by) ? ax : (ax + (((bx - ax) * (y - ay)) / (by - ay)));

            left = (x < left) ? x : left;
            right = (x > right) ? x : right;
            if (ay == by) {
                left = (bx < left) ? bx : left;
                right = (bx > right) ? bx : right;
            }
        }
        if (left <= right) {
            fb_fill(left, y, right + 1, y + 1, colour);
        }
    }
}

void compass_card_draw(int32_t y, int32_t h, uint16_t bearing, const char *distance, const char *direction)
{
    int32_t cx = WIDGET_SAFE + 12 + COMPASS_R;
    int32_t cy = y + (h / 2);
    int32_t text_x = cx + COMPASS_R + 18;
    double a = (double)bearing * 0.017453292519943295; // double: sin() and cos() are in already (position.c)
    double s = sin(a);
    double c = cos(a);
    uint16_t blue = paint_rgb(COMPASS_BLUE);
    // the arrow: its tip towards the station, two wings back from the centre, the centre between them
    int32_t tip_x = cx + (int32_t)lround(s * (COMPASS_R - 6));
    int32_t tip_y = cy - (int32_t)lround(c * (COMPASS_R - 6));
    int32_t tail_x = cx - (int32_t)lround(s * (COMPASS_R - 14));
    int32_t tail_y = cy + (int32_t)lround(c * (COMPASS_R - 14));
    int32_t wing_x = (int32_t)lround(c * 7);
    int32_t wing_y = (int32_t)lround(s * 7);

    card_draw(y, y + h, WIDGET_CORNER, false, 0);
    draw_ring(cx, cy, 4 * COMPASS_R, 4 * 2, THEME_COLOUR_TEXT_DIM);
    draw_text(cx, cy - COMPASS_R + 4, "N", &font_roboto12_bold, FONT_ALIGN_CENTER, THEME_COLOUR_TEXT_LABEL);
    fill_triangle(tip_x, tip_y, tail_x + wing_x, tail_y + wing_y, cx, cy, blue);
    fill_triangle(tip_x, tip_y, cx, cy, tail_x - wing_x, tail_y - wing_y, blue);
    draw_text(text_x, y + 10, distance, &font_roboto32_bold, FONT_ALIGN_LEFT, THEME_COLOUR_TEXT);
    font_draw_text(text_x, y + h - 10 - font_roboto17_bold.line_height, direction, &font_roboto17_bold, FONT_ALIGN_LEFT,
                   blue);
}

void note_card_draw(int32_t y0, int32_t y1, const char *text)
{
    const font_t *font = &font_roboto17;
    int32_t width = FB_WIDTH - (2 * WIDGET_SAFE) - (2 * NOTE_PAD);
    int32_t y = y0 + NOTE_PAD - 2;
    char line[64];

    card_draw(y0, y1, WIDGET_CORNER, false, 0);
    while (*text && ((y + font->line_height) <= (y1 - NOTE_PAD + 4))) {
        const char *p = text;
        const char *space = NULL; // the last space on the line so far: the break there
        size_t n = 0;

        while (*p) {
            const char *next = p;

            (void)font_utf8_next(&next);
            size_t k = (size_t)(next - p);

            if ((n + k) >= sizeof(line)) {
                break;
            }
            memcpy(&line[n], p, k);
            line[n + k] = 0;
            if (font_text_width(font, line) > width) {
                break;
            }
            if (*p == ' ') {
                space = p;
            }
            n += k;
            p = next;
        }
        if (*p && space && (space > text)) { // the line broken at its last space
            n = (size_t)(space - text);
            p = space + 1;
        }
        if (n == 0) { // one character wider than the line: on its own
            (void)font_utf8_next(&p);
            n = (size_t)(p - text);
        }
        memcpy(line, text, n);
        line[n] = 0;
        draw_text(WIDGET_SAFE + NOTE_PAD, y, line, font, FONT_ALIGN_LEFT, THEME_COLOUR_TEXT);
        y += font->line_height;
        text = p;
        while (*text == ' ') {
            text++;
        }
    }
}

// an up (or down) mark, w wide, its top at y
static void draw_mark(int32_t x, int32_t y, int32_t w, bool up, uint16_t colour)
{
    int32_t h = (w * 7) / 8;

    if (up) {
        fill_triangle(x + (w / 2), y, x, y + h, x + w, y + h, colour);
    } else {
        fill_triangle(x, y, x + w, y, x + (w / 2), y + h, colour);
    }
}

#define SCAN_MARK      8 // the up / down marks' width
#define SCAN_RIGHT     (FB_WIDTH - WIDGET_SAFE - 8)
#define SCAN_RIGHT_GAP 8 // at least between the right text and what is left of it

void scan_card_draw(int32_t y, int32_t h, const scan_card_t *card)
{
    const font_t *title_font = &font_roboto17_bold;
    const font_t *hint_font = &font_roboto14;
    uint16_t colour = theme_colour(card->colour);
    int32_t x = WIDGET_SAFE + CARD_EDGE + 8;
    bool two_lines = (h >= 40) && card->hint;
    int32_t title_y = two_lines ? (y + 4) : (y + ((h - title_font->line_height) / 2));
    int32_t hint_y = title_y + title_font->line_height + 1;
    int32_t hint_x = x + (2 * SCAN_MARK) + 9;
    int32_t title_end = x + font_text_width(title_font, card->title);

    if (!fb_window_rows(y, y + h)) {
        return;
    }
    card_draw(y, y + h, CARD_RADIUS, true, colour);
    font_draw_text(x, title_y, card->title, title_font, FONT_ALIGN_LEFT, colour);
    if (card->arrow != 0) {
        draw_mark(title_end + 6, title_y + ((title_font->line_height - SCAN_MARK) / 2), SCAN_MARK + 2,
                  card->arrow > 0, colour);
        title_end += 6 + SCAN_MARK + 2;
    }
    // The right text (the VFO scan's range) beside the title; where a long title (other languages) leaves no room, at
    // the hint's end; where neither has room, not shown: the title and the hint first (#528)
    if (card->right) {
        int32_t from = SCAN_RIGHT - font_text_width(hint_font, card->right) - SCAN_RIGHT_GAP;

        if (title_end <= from) {
            draw_text(SCAN_RIGHT, title_y + (title_font->line_height - hint_font->line_height) - 1, card->right,
                      hint_font, FONT_ALIGN_RIGHT, THEME_COLOUR_TEXT_SECOND);
        } else if (two_lines && ((hint_x + font_text_width(hint_font, card->hint)) <= from)) {
            draw_text(SCAN_RIGHT, hint_y, card->right, hint_font, FONT_ALIGN_RIGHT, THEME_COLOUR_TEXT_SECOND);
        }
    }
    if (two_lines) {
        int32_t mark_y = hint_y + ((hint_font->line_height - SCAN_MARK) / 2);
        uint16_t dim = theme_colour(THEME_COLOUR_TEXT_LABEL);

        draw_mark(x, mark_y, SCAN_MARK, true, dim);
        draw_mark(x + SCAN_MARK + 3, mark_y, SCAN_MARK, false, dim);
        draw_text(hint_x, hint_y, card->hint, hint_font, FONT_ALIGN_LEFT, THEME_COLOUR_TEXT_LABEL);
    }
    if (card->bar >= 0) {
        int32_t w = ((SCAN_RIGHT - x) * card->bar) / 1000;

        draw_fill_rect(x, y + h - 4, w, 2, card->colour);
    }
}

// A faded card: its face halfway to the background, its edge too (the dual watch's other path while one receives)
void card_draw_faded(int32_t y0, int32_t y1, int32_t radius, bool has_edge, uint16_t edge)
{
    int32_t w = FB_WIDTH - (2 * WIDGET_SAFE);
    uint16_t background = theme_colour(THEME_COLOUR_BACKGROUND);

    paint_round_rect(WIDGET_SAFE, y0, w, y1 - y0, radius, paint_mix(theme_card(), background, CARD_FADE),
                     FB_ALPHA_OPAQUE);
    if (has_edge) {
        paint_round_rect_cols(WIDGET_SAFE, y0, w, y1 - y0, radius, paint_mix(edge, background, CARD_FADE),
                              FB_ALPHA_OPAQUE, 0, WIDGET_SAFE + CARD_EDGE);
    }
}

uint16_t card_edge_dimmed(uint16_t edge)
{
    return paint_mix(edge, theme_card(), CARD_EDGE_DIM);
}

// A framed card: a frame all round in the colour, its face tinted toward it by tint (of 256), the colour's edge on
// the left when edge (the dual watch: the selected path framed in the accent colour; the receiving one lit)
void card_draw_framed(int32_t y0, int32_t y1, int32_t radius, uint16_t colour, int32_t tint, bool edge)
{
    card_box_framed_draw(WIDGET_SAFE, y0, FB_WIDTH - (2 * WIDGET_SAFE), y1 - y0, radius, colour, tint, edge);
}

void card_box_framed_draw(int32_t x, int32_t y, int32_t w, int32_t h, int32_t radius, uint16_t colour, int32_t tint,
                          bool edge)
{
    // the frame halfway to the card's face (#368: the full colour looked harsh)
    paint_round_rect(x, y, w, h, radius, paint_mix(theme_card(), colour, CARD_FRAME_STRENGTH), FB_ALPHA_OPAQUE);
    paint_round_rect(x + CARD_FRAME, y + CARD_FRAME, w - (2 * CARD_FRAME), h - (2 * CARD_FRAME), radius - CARD_FRAME,
                     paint_mix(theme_card(), colour, tint), FB_ALPHA_OPAQUE);
    if (edge) {
        paint_round_rect_cols(x, y, w, h, radius, colour, FB_ALPHA_OPAQUE, 0, x + CARD_EDGE);
    }
}

static int32_t icon_width(icons_id_t icon)
{
    return (icon == ICONS_COUNT) ? 0 : (((icon == ICONS_SQUELCH) ? ICONS_SQUELCH_WIDTH : ICONS_WIDTH) + 3);
}

int32_t chip_width(icons_id_t icon, const char *text, const font_t *font)
{
    return icon_width(icon) + font_text_width(font, text) + (2 * CHIP_PADDING);
}

// A chip at most max_w wide: its text cut with "..." when it is wider
static int32_t chip_paint(int32_t x, int32_t y, icons_id_t icon, const char *text, const font_t *font,
                          theme_colour_t colour, bool strong, int32_t max_w)
{
    theme_colour_t fg = strong ? colour : THEME_COLOUR_TEXT_LABEL;
    int32_t icon_w = icon_width(icon);
    int32_t w = chip_width(icon, text, font);
    bool cut = (w > max_w);
    int32_t text_y = y + ((WIDGET_CHIP_HEIGHT - font->line_height) / 2);

    w = cut ? max_w : w;
    if (!fb_window_rows(y, y + WIDGET_CHIP_HEIGHT)) {
        return x + w + CHIP_GAP;
    }
    paint_round_rect(x, y, w, WIDGET_CHIP_HEIGHT, CHIP_RADIUS, theme_colour(colour), CHIP_TINT);
    if (icon != ICONS_COUNT) {
        icons_draw(x + CHIP_PADDING - 2, y + ((WIDGET_CHIP_HEIGHT - ICONS_SIZE) / 2), icon, fg);
    }
    if (cut) {
        draw_text_fitted(x + CHIP_PADDING + icon_w, text_y, text, font, w - (2 * CHIP_PADDING) - icon_w, fg);
    } else {
        font_draw_text(x + CHIP_PADDING + icon_w, text_y, text, font, FONT_ALIGN_LEFT, theme_colour(fg));
    }
    return x + w + CHIP_GAP;
}

int32_t chip_draw_icon(int32_t x, int32_t y, icons_id_t icon, const char *text, const font_t *font,
                       theme_colour_t colour, bool strong)
{
    return chip_paint(x, y, icon, text, font, colour, strong, INT32_MAX);
}

int32_t chip_draw(int32_t x, int32_t y, const char *text, const font_t *font, theme_colour_t colour, bool strong)
{
    return chip_draw_icon(x, y, ICONS_COUNT, text, font, colour, strong);
}

void chip_row_add(chip_row_t *row, icons_id_t icon, const char *text, theme_colour_t colour, bool strong)
{
    if ((row->count < CHIP_ROW_MAX) && (text != NULL)) {
        row->chip[row->count++] = (chip_t){icon, text, colour, strong};
    }
}

// Each chip's line (the width from x on): a chip goes to the next line when it doesn't fit after the one before;
// returns the lines (0: no chip)
static int place(const chip_row_t *row, const font_t *font, int32_t width, uint8_t *line)
{
    int lines = 0;
    int32_t used = 0;

    for (int i = 0; i < row->count; i++) {
        int32_t w = chip_width(row->chip[i].icon, row->chip[i].text, font);

        if ((lines == 0) || ((used > 0) && ((used + w) > width))) {
            lines++;
            used = 0;
        }
        line[i] = (uint8_t)(lines - 1);
        used += w + CHIP_GAP;
    }
    return lines;
}

int chip_row_lines(const chip_row_t *row, const font_t *font, int32_t width)
{
    uint8_t line[CHIP_ROW_MAX];

    return place(row, font, width, line);
}

void chip_row_draw(const chip_row_t *row, int32_t x, int32_t y, int32_t width, const font_t *font)
{
    uint8_t line[CHIP_ROW_MAX];
    int32_t cx = x;

    // its widths worked out only in the strips it may reach (a line per chip at most)
    if ((row->count == 0) || !fb_window_rows(y, y + ((row->count - 1) * CHIP_ROW_PITCH) + WIDGET_CHIP_HEIGHT)) {
        return;
    }
    (void)place(row, font, width, line);
    for (int i = 0; i < row->count; i++) {
        const chip_t *c = &row->chip[i];

        if ((i > 0) && (line[i] != line[i - 1])) {
            cx = x;
        }
        cx = chip_paint(cx, y + (line[i] * CHIP_ROW_PITCH), c->icon, c->text, font, c->colour, c->strong,
                        (x + width) - cx);
    }
}

void band_draw(int32_t y, int32_t h, uint16_t colour, bool lighter_top)
{
    uint16_t edge = paint_mix(colour, paint_rgb(lighter_top ? 0xFFFFFF : 0x000000), lighter_top ? 28 : 56);

    paint_vgradient(0, y, FB_WIDTH, h, lighter_top ? edge : colour, lighter_top ? colour : edge);
}

// The tiles' colours by icon (the same on every theme, as the modes' colours)
static uint32_t tile_rgb(icons_id_t icon)
{
    static const uint32_t rgb[ICONS_COUNT] = {
        [ICONS_TALKGROUP] = 0x2F80ED,   [ICONS_CONTACT] = 0x2F80ED,  [ICONS_TONE] = 0xBB6BD9,
        [ICONS_SCAN] = 0xF2994A,        [ICONS_TX] = 0xEB5757,       [ICONS_ZONE] = 0xF2994A,
        [ICONS_CHANNEL] = 0x2BB3A3,     [ICONS_SIGNAL] = 0x27AE60,   [ICONS_INFO] = 0x828282,
        [ICONS_SETTINGS] = 0x6C7A89,    [ICONS_HISTORY] = 0x9B51E0,  [ICONS_RADIO_INFO] = 0x27AE60,
        [ICONS_SATELLITE] = 0x5B7CFA,   [ICONS_LOCATION] = 0xEB5757, [ICONS_KEYPAD] = 0x6C7A89,
        [ICONS_CONTACT_ADD] = 0x2F80ED, [ICONS_SLIDERS] = 0x6C7A89,  [ICONS_DISPLAY] = 0x2D9CDB,
        [ICONS_SOUND] = 0xE0A800,       [ICONS_LANGUAGE] = 0x2D9CDB, [ICONS_WRENCH] = 0x6C7A89,
        [ICONS_THEME] = 0xBB6BD9,       [ICONS_FM_RADIO] = 0xEB5757, [ICONS_STEREO] = 0xEB5757,
        [ICONS_LOCK] = 0x828282,        [ICONS_MAIL] = 0x2BA3D9,     [ICONS_SQUELCH] = 0x828282,
        [ICONS_APRS] = 0x2F80ED,        [ICONS_IMAGE] = 0x27AE60,
    };

    return rgb[icon];
}

int32_t tile_draw(int32_t x, int32_t y, int32_t w, int32_t h, int32_t radius, icons_id_t icon)
{
    uint16_t colour = paint_rgb(tile_rgb(icon));

    // a faint tint of the icon's colour, the icon in it (#368: the solid tiles looked heavy)
    paint_round_rect(x, y, w, h, radius, colour, TILE_TINT);
    icons_draw_native(x + ((w - ICONS_WIDTH) / 2), y + ((h - ICONS_SIZE) / 2), icon, colour);
    return x + w;
}

#define MODE_BOX_RADIUS WIDGET_CORNER
#define MODE_BOX_PAD    8 // each side of the widest name

int32_t mode_box_width(const font_t *font)
{
    // the widest name of each font asked for, worked out once (the dual watch's header and the bottom bar: two fonts)
    static const font_t *measured[2];
    static int32_t widths[2];
    static uint8_t next;

    for (int i = 0; i < 2; i++) {
        if (measured[i] == font) {
            return widths[i] + (2 * MODE_BOX_PAD);
        }
    }

    int32_t width = 0;

    for (uint8_t mode = 0; mode < CODEPLUG_MODES; mode++) {
        int32_t w = font_text_width(font, codeplug_mode_name(mode));

        width = (w > width) ? w : width;
    }
    measured[next] = font;
    widths[next] = width;
    next ^= 1;
    return width + (2 * MODE_BOX_PAD);
}

// How far in a row of the box's small cut corners starts (MODE_BOX_RADIUS 3: 2, 1, 0 from its top or its foot)
static int32_t corner_inset(int32_t row, int32_t h)
{
    int32_t from_edge = (row < (h / 2)) ? row : (h - 1 - row);

    return (from_edge < MODE_BOX_RADIUS) ? ((MODE_BOX_RADIUS - 1) - from_edge) : 0;
}

// Raised, as the bottom bar it sits on: the accent lighter at the top to darker at the foot, its top row lit, a
// shadow row under it
int32_t mode_box_draw(int32_t x, int32_t y, int32_t h, const char *mode, const font_t *font)
{
    int32_t w = mode_box_width(font);
    uint16_t accent = theme_colour(THEME_COLOUR_ACCENT);
    uint16_t white = paint_rgb(0xFFFFFF);
    uint16_t black = paint_rgb(0x000000);
    uint16_t top = paint_mix(accent, white, 56);
    uint16_t foot = paint_mix(accent, black, 56);

    if (!fb_window_rows(y, y + h + 1)) {
        return x + w;
    }
    for (int32_t row = 0; row < h; row++) {
        int32_t in = corner_inset(row, h);

        fb_blend_span(x + in, x + w - in, y + row, paint_mix(top, foot, (row * 256) / h), FB_ALPHA_OPAQUE);
    }
    fb_blend_span(x + MODE_BOX_RADIUS - 1, x + w - MODE_BOX_RADIUS + 1, y, white, 5);
    fb_blend_span(x + MODE_BOX_RADIUS, x + w - MODE_BOX_RADIUS, y + h, black, 5);
    font_draw_text(x + (w / 2), y + ((h - font->line_height) / 2), mode, font, FONT_ALIGN_CENTER,
                   theme_colour(THEME_COLOUR_ON_ACCENT));
    return x + w;
}

#define SWITCH_KNOB 14

int32_t switch_draw(int32_t right, int32_t y, bool on)
{
    int32_t x = right - SWITCH_WIDTH;
    int32_t kx = on ? (x + SWITCH_WIDTH - 2 - SWITCH_KNOB) : (x + 2);

    paint_round_rect(x, y, SWITCH_WIDTH, SWITCH_HEIGHT, SWITCH_HEIGHT / 2,
                     theme_colour(on ? THEME_COLOUR_RX : THEME_COLOUR_TEXT_DIM), FB_ALPHA_OPAQUE);
    paint_round_rect(kx, y + 2, SWITCH_KNOB, SWITCH_KNOB, SWITCH_KNOB / 2, paint_rgb(0xFFFFFF), FB_ALPHA_OPAQUE);
    return x;
}

int switch_value(const char *value)
{
    if (!value) {
        return -1;
    }
    return (strcmp(value, text(TEXT_ON)) == 0) ? 1 : ((strcmp(value, text(TEXT_OFF)) == 0) ? 0 : -1);
}

#define LEVEL_ALPHA     4 // of FB_ALPHA_OPAQUE: a level bar's empty part, faint
#define SEPARATOR_ALPHA 7 // of FB_ALPHA_OPAQUE: a separator, faint

void level_bar_draw(int32_t x, int32_t y, int32_t w, int32_t h, int level, theme_colour_t colour)
{
    int32_t fill = (w * CLAMP(level, 0, 100)) / 100;

    paint_round_rect(x, y, w, h, h / 2, theme_colour(THEME_COLOUR_TEXT_DIM), LEVEL_ALPHA);
    if (fill > 0) {
        paint_round_rect(x, y, fill, h, h / 2, theme_colour(colour), FB_ALPHA_OPAQUE); // short: its ends smaller
    }
}

void level_bar_draw_vertical(int32_t x, int32_t y, int32_t w, int32_t h, int level, theme_colour_t colour)
{
    int32_t fill = (h * CLAMP(level, 0, 100)) / 100;

    paint_round_rect(x, y, w, h, w / 2, theme_colour(THEME_COLOUR_TEXT_DIM), LEVEL_ALPHA);
    if (fill > 0) {
        paint_round_rect(x, y + h - fill, w, fill, w / 2, theme_colour(colour), FB_ALPHA_OPAQUE); // as filled, no more
    }
}

void separator_draw(int32_t x, int32_t y, int32_t w)
{
    paint_fill(x, y, w, 1, theme_colour(THEME_COLOUR_TEXT_DIM), SEPARATOR_ALPHA);
}

#define TAG_RADIUS WIDGET_CORNER
#define TAG_PAD    6

int32_t tag_width(icons_id_t icon, const char *text, const font_t *font)
{
    return (2 * TAG_PAD) + ((icon < ICONS_COUNT) ? ICONS_WIDTH : 0) +
           ((text && text[0]) ? (font_text_width(font, text) + ((icon < ICONS_COUNT) ? 4 : 0)) : 0);
}

int32_t tag_draw(int32_t x, int32_t y, int32_t h, icons_id_t icon, const char *text, const font_t *font,
                 theme_colour_t fill)
{
    int32_t w = tag_width(icon, text, font);
    int32_t cx = x + TAG_PAD;

    if (!fb_window_rows(y, y + h)) {
        return x + w;
    }
    paint_round_rect(x, y, w, h, TAG_RADIUS, theme_colour(fill), FB_ALPHA_OPAQUE);
    if (icon < ICONS_COUNT) {
        cx += icons_draw(cx, y + ((h - ICONS_SIZE) / 2), icon, THEME_COLOUR_WHITE) + 4;
    }
    if (text && text[0]) {
        draw_text(cx, y + ((h - font->line_height) / 2), text, font, FONT_ALIGN_LEFT, THEME_COLOUR_WHITE);
    }
    return x + w;
}

void header_line_draw(int32_t y, const char *left, const char *right)
{
    int32_t right_x = FB_WIDTH - WIDGET_SAFE;

    if (!fb_window_rows(y - 4, y + font_roboto17_bold.line_height + 4)) {
        return;
    }
    if (right && right[0]) {
        draw_text(right_x, y, right, &font_roboto17, FONT_ALIGN_RIGHT, THEME_COLOUR_TEXT_LABEL);
        right_x -= font_text_width(&font_roboto17, right) + 12;
    }
    if (left && left[0]) {
        draw_text_fitted(WIDGET_SAFE, y, left, &font_roboto17_bold, right_x - WIDGET_SAFE, THEME_COLOUR_TEXT);
    }
}
