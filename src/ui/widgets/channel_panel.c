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
#include "text.h"
#include "settings.h"
#include "gps.h"
#include "position.h"

// Layout of docs/ui-design.md 5.1 in the card style (card.c), in LCD pixels, between the safe margins (WIDGET_SAFE).
// The items from PANEL_TOP down to the S meter (PANEL_BOTTOM): zone, the name on a card, RX and TX on cards with their
// colour edges, the chips (the talk group or tone, the code or squelch: on two lines or more when they don't fit one),
// the last heard callers. Placed by layout_fit() (the ai repo's OpenDM32/notes/auto_layout.html, #551): RX and TX on
// tall cards when there is room, else slim; the name in 32 px, 24 px when even slim cards leave no room; then the
// second caller left out, then the first, then the zone. With the frequencies hidden the name takes their room (44 px)
#define PANEL_TOP    38
#define PANEL_BOTTOM 250 // the S meter (channel_screen.c)
enum {
    ITEM_ZONE,
    ITEM_NAME,
    ITEM_RX,
    ITEM_TX,
    ITEM_LINE,
    ITEM_POSITION,
    ITEM_RECENT,
    ITEMS = ITEM_RECENT + CHANNEL_PANEL_RECENT
};
#define CARD_GAP          4 // under each card
#define FREQ_CARD_H       26
#define IN_X              (WIDGET_SAFE + 10)            // text on a card without an edge
#define FREQ_IN_X         (WIDGET_SAFE + CARD_EDGE + 8) // text on a card after its colour edge
#define FREQ_TALL_MIN     38 // a tall card's row: its least (the card 34), and its usual (the card 48)
#define FREQ_TALL_PREF    52
#define FREQ_ROW          30 // a slim card's row
#define NAME_ROW_32       42 // the name's row with 32 px (its line 38 on the card), usual 48; with 24 px
#define NAME_ROW_32_PREF  48
#define NAME_ROW_24       33
#define NAME_ROW_44       56
#define ZONE_ROW          24
#define LINE_ROW          32 // the chips' first line (centred in it), each line more CHIP_ROW_PITCH
#define CHIPS_WIDTH       (FB_WIDTH - (2 * WIDGET_SAFE))
#define FREQ_TALL_LABEL_X 26                           // the frequency after "RX" / "TX", as on a slim card
#define UNIT_RIGHT        (FB_WIDTH - WIDGET_SAFE - 8) // "MHz" ends here
#define RECENT_ROW_HEIGHT 22
#define RECENT_DOT_Q      12 // the dot before a caller: 3 px radius in quarter pixels

// The colour edge and the RX / TX label of a frequency card: green RX, red TX, dimmed (as the VFO card the keys don't
// change: a channel's frequencies are not changed here)
static uint16_t edge_colour(bool tx)
{
    return card_edge_dimmed(theme_colour(tx ? THEME_COLOUR_TX : THEME_COLOUR_RX));
}

// A slim card: its colour edge, the label, the frequency and "MHz" on one line
static void draw_frequency(int32_t y, const char *frequency, bool tx)
{
    const font_t *font = &font_roboto20;
    uint16_t colour = edge_colour(tx);
    int32_t text_y = y + ((FREQ_CARD_H - font->line_height) / 2);

    if (!fb_window_rows(y, y + FREQ_CARD_H)) {
        return;
    }
    card_draw(y, y + FREQ_CARD_H, CARD_RADIUS_SLIM, true, colour);
    font_draw_text(FREQ_IN_X, y + ((FREQ_CARD_H - font_roboto12_bold.line_height) / 2),
                   text(tx ? TEXT_UI_TX : TEXT_UI_RX), &font_roboto12_bold, FONT_ALIGN_LEFT, colour);
    draw_text(FREQ_IN_X + FREQ_TALL_LABEL_X, text_y, frequency, font, FONT_ALIGN_LEFT,
              (tx ? THEME_COLOUR_TEXT_LABEL : THEME_COLOUR_TEXT));
    draw_text(UNIT_RIGHT, y + ((FREQ_CARD_H - FREQ_UNIT_FONT->line_height) / 2), "MHz", FREQ_UNIT_FONT,
              FONT_ALIGN_RIGHT, THEME_COLOUR_TEXT_DIM);
}

// A taller card (no last heard callers), RX and TX the same: the label and the frequency in the channel's style
// (freq_text.h: its last two digits small) on one line, centred on the card, "MHz" in its top right corner (as the VFO
// screen's: on the line it reached the digits)
static void draw_frequency_tall(int32_t y, int32_t h, const char *frequency, bool tx)
{
    const freq_style_t *style = &FREQ_STYLE_CHANNEL;
    uint16_t colour = edge_colour(tx);
    // the digits' ink centred (Saira's digits: 0.6 of its ascent high): the baseline under the middle by half of it
    int32_t baseline = y + (h / 2) + ((style->large->ascent * 3) / 10);

    if (!fb_window_rows(y, y + h)) {
        return;
    }
    card_draw(y, y + h, CARD_RADIUS, true, colour);
    font_draw_text(FREQ_IN_X, baseline - font_roboto12_bold.ascent, text(tx ? TEXT_UI_TX : TEXT_UI_RX),
                   &font_roboto12_bold, FONT_ALIGN_LEFT, colour);
    (void)freq_text_draw(FREQ_IN_X + FREQ_TALL_LABEL_X, baseline - style->large->ascent, frequency, style,
                         (tx ? THEME_COLOUR_TEXT_LABEL : THEME_COLOUR_TEXT));
    draw_text(UNIT_RIGHT, y + 3, "MHz", FREQ_UNIT_FONT, FONT_ALIGN_RIGHT, THEME_COLOUR_TEXT_DIM);
}

static void item_set(layout_item_t *item, uint8_t level, uint8_t size, int16_t min, int16_t pref)
{
    item->size[level] = size;
    item->min[level] = min;
    item->pref[level] = pref;
    item->levels = (uint8_t)(level + 1);
}

// The items for this data (the chips' lines counted), and the name's fonts for its levels
// The name's fonts, a level each: 44 px only with the frequencies hidden (from [0]), else from [1]
static const font_t *const NAME_FONTS[] = {&font_roboto44_bold, &font_roboto32_bold, &font_roboto24_bold};

static void fill_items(layout_item_t *items, const font_t *const **name_fonts, const channel_panel_data_t *data,
                       int chip_lines)
{
    bool hidden = ((data->removed & CHANNEL_PANEL_FREQUENCIES) != 0);
    bool tall = (data->frequency != NULL);
    bool no_tx = (data->tx_frequency == NULL) && (data->scan == NULL); // receive only (#648): RX alone

    memset(items, 0, sizeof(layout_item_t) * ITEMS);
    for (int i = 0; i < ITEMS; i++) {
        items[i].importance = 1;
    }
    item_set(&items[ITEM_ZONE], 0, 17, ZONE_ROW, ZONE_ROW);
    items[ITEM_ZONE].drop = CHANNEL_PANEL_RECENT + 2; // after the position and the callers
    items[ITEM_ZONE].removed = ((data->removed & CHANNEL_PANEL_ZONE) != 0);

    // the name: its importance 2, so RX and TX go slim before it goes down; the frequencies hidden, all room to it
    // (*name_fonts: its levels' fonts)
    layout_item_t *name = &items[ITEM_NAME];
    int level = 0;

    *name_fonts = hidden ? &NAME_FONTS[0] : &NAME_FONTS[1];
    if (hidden) {
        item_set(name, level++, 44, NAME_ROW_44, INT16_MAX);
    }
    item_set(name, level++, 32, NAME_ROW_32, hidden ? INT16_MAX : NAME_ROW_32_PREF);
    item_set(name, level, 24, NAME_ROW_24, hidden ? INT16_MAX : NAME_ROW_24);
    name->weight = 1;
    name->importance = 2;

    for (int i = ITEM_RX; i <= ITEM_TX; i++) {
        layout_item_t *f = &items[i];

        level = 0;
        if (tall) {
            item_set(f, level++, 30, FREQ_TALL_MIN, FREQ_TALL_PREF);
        }
        item_set(f, level, 20, FREQ_ROW, FREQ_ROW);
        f->weight = 2;
        f->group = 1;
        f->removed = hidden || ((i == ITEM_TX) && no_tx);
    }

    int16_t line = (int16_t)(LINE_ROW + (CHIP_ROW_PITCH * ((chip_lines > 1) ? (chip_lines - 1) : 0)));

    item_set(&items[ITEM_LINE], 0, 17, line, line);
    items[ITEM_LINE].removed = ((data->removed & CHANNEL_PANEL_LINE) != 0);

    // 20 px, 17 px when the rest is at its smallest: before the callers are left out (#681)
    item_set(&items[ITEM_POSITION], 0, 20, OWN_POSITION_ROW_H, OWN_POSITION_ROW_H);
    item_set(&items[ITEM_POSITION], 1, 17, OWN_POSITION_ROW_SMALL, OWN_POSITION_ROW_SMALL);
    items[ITEM_POSITION].drop = CHANNEL_PANEL_RECENT + 1; // left out after the callers, before the zone
    items[ITEM_POSITION].removed = !data->own_position || ((data->removed & CHANNEL_PANEL_POSITION) != 0);

    for (int i = 0; i < CHANNEL_PANEL_RECENT; i++) {
        layout_item_t *r = &items[ITEM_RECENT + i];

        item_set(r, 0, 17, RECENT_ROW_HEIGHT, RECENT_ROW_HEIGHT);
        r->drop = (uint8_t)(CHANNEL_PANEL_RECENT - i); // the last one first
        r->removed = ((data->removed & CHANNEL_PANEL_RECENT_ROWS) != 0) || (i >= data->recent_count);
    }
}

// The chips: the talk group or tone (its icon, in the accent colour), its detail, then the squelch (or the monitor in
// the warning colour, #313) or the mode's code (P25: the NAC). An FM channel without a tone: its squelch only
static void fill_chips(chip_row_t *chips, const channel_panel_data_t *data)
{
    chips->count = 0;
    if ((data->line_icon >= ICONS_COUNT) && !data->line_right && !data->line_distance) {
        return;
    }
    if (data->line_text) {
        chip_row_add(chips, data->line_icon, data->line_text, THEME_COLOUR_ACCENT, true);
    }
    if (data->line_detail) {
        chip_row_add(chips, ICONS_COUNT, data->line_detail, THEME_COLOUR_TEXT_DIM, false);
    }
    if (data->line_distance) {
        chip_row_add(chips, ICONS_LOCATION, data->line_distance, THEME_COLOUR_TEXT_DIM, false);
    }
    if (data->line_right) {
        bool monitor = data->line_right_squelch && data->line_right_monitor;

        chip_row_add(chips, data->line_right_squelch ? (monitor ? ICONS_SOUND : ICONS_SQUELCH) : ICONS_COUNT,
                     data->line_right, monitor ? THEME_COLOUR_WARNING : THEME_COLOUR_TEXT_DIM, monitor);
    }
}

bool own_position_text(char *out, size_t size)
{
    int32_t latitude, longitude;

    if (gps_position(&latitude, &longitude)) {
        position_format_dms(out, size, latitude * 10, longitude * 10); // 1/10000 -> 1/100000 degree
        return true;
    }
    snprintf(out, size, "%s %s", text(TEXT_GPS), (settings.gps >= GPS_MODE_ON) ? "--" : text(TEXT_OFF));
    return false;
}

void own_position_draw(int32_t y, int32_t h, const font_t *font)
{
    char buffer[40];

    if (!fb_window_rows(y - 2, y + h + 2)) {
        return;
    }
    (void)own_position_text(buffer, sizeof(buffer));
    if (font_text_width(font, buffer) > (FB_WIDTH - (2 * WIDGET_SAFE))) {
        font = &font_roboto17; // too wide (a long language's "Off"): a size smaller
    }
    draw_text(FB_WIDTH / 2, y + ((h - font->line_height) / 2), buffer, font, FONT_ALIGN_CENTER,
              THEME_COLOUR_WARNING);
}

void channel_panel_draw(const channel_panel_data_t *data)
{
    // placed once per frame (ui_frame()): the screen is drawn in strips, each calls this with the same data
    static layout_item_t items[ITEMS];
    static uint32_t placed_frame;
    static bool placed;
    static const font_t *const *name_fonts; // the name's levels' fonts (fill_items())
    const int32_t x = WIDGET_MARGIN;
    chip_row_t chips;

    fill_chips(&chips, data);
    if (!placed || (placed_frame != ui_frame())) {
        placed = true;
        placed_frame = ui_frame();
        fill_items(items, &name_fonts, data, chip_row_lines(&chips, &font_roboto17, CHIPS_WIDTH));
        layout_fit(items, ITEMS, PANEL_TOP, PANEL_BOTTOM);
    }

    const layout_item_t *zone = &items[ITEM_ZONE];
    const layout_item_t *name = &items[ITEM_NAME];
    const layout_item_t *rx = &items[ITEM_RX];
    const layout_item_t *tx = &items[ITEM_TX];
    const layout_item_t *line = &items[ITEM_LINE];
    const layout_item_t *position = &items[ITEM_POSITION];

    if (data->zone && layout_item_shown(zone) && fb_window_rows(zone->y - 4, zone->y + zone->height + 4)) {
        draw_text(x, zone->y, data->zone, &font_roboto17, FONT_ALIGN_LEFT, THEME_COLOUR_TEXT_LABEL);
    }

    if (data->name) {
        // its level's font; 44 px may give way to 32 px (two lines, Chinese) in layout_text(), as before; 32 and 24 px
        // alone (one line, cut with "..." when long)
        const font_t *const *fonts = &name_fonts[name->level];

        card_draw(name->y, name->y + name->height - CARD_GAP, CARD_RADIUS, false, 0);
        layout_text(data->name, fonts, (*fonts == &font_roboto44_bold) ? 2 : 1, IN_X, name->y, FB_WIDTH - (2 * IN_X),
                    name->height - CARD_GAP, THEME_COLOUR_TEXT);
    }

    if (layout_item_shown(rx)) {
        bool tall = (rx->levels > 1) && (rx->level == 0); // tall cards are the first of two levels

        if (data->frequency) {
            if (tall) {
                draw_frequency_tall(rx->y, rx->height - CARD_GAP, data->frequency, false);
            } else {
                draw_frequency(rx->y, data->frequency, false);
            }
        }
        if (data->scan) {
            scan_card_draw(tx->y, tall ? (tx->height - CARD_GAP) : FREQ_CARD_H, data->scan);
        } else if (data->tx_frequency) {
            if (tall) {
                draw_frequency_tall(tx->y, tx->height - CARD_GAP, data->tx_frequency, true);
            } else {
                draw_frequency(tx->y, data->tx_frequency, true);
            }
        }
    }

    if (layout_item_shown(line) && (chips.count > 0)) {
        chip_row_draw(&chips, WIDGET_SAFE, line->y + ((LINE_ROW - WIDGET_CHIP_HEIGHT) / 2), CHIPS_WIDTH,
                      &font_roboto17);
    }

    if (layout_item_shown(position)) {
        own_position_draw(position->y, position->height, (position->level == 0) ? &font_roboto20 : &font_roboto17);
    }

    // The last heard callers: the chips above are the channel's TX contact, not the caller's talk group, so each row
    // carries its own TG (or "PC"); the newest one's dot in the receive colour. The timeslot is on the status bar.
    for (uint8_t row = 0; row < CHANNEL_PANEL_RECENT; row++) {
        const char *name = data->recent[row];
        const char *detail = data->recent_detail[row];
        const char *when = data->recent_when[row];
        const layout_item_t *item = &items[ITEM_RECENT + row];
        int32_t y = item->y;
        int32_t lx = WIDGET_SAFE + 12;
        int32_t right_width;
        int32_t detail_width;
        int32_t name_width;

        if (!layout_item_shown(item) || !name || !fb_window_rows(y - 2, y + RECENT_ROW_HEIGHT)) {
            continue;
        }
        draw_fill_circle(WIDGET_SAFE + 4, y + (font_roboto17.line_height / 2), RECENT_DOT_Q,
                         (row == 0) ? THEME_COLOUR_RX : THEME_COLOUR_TEXT_DIM);
        right_width = when ? font_text_width(&font_roboto14, when) : 0;
        detail_width = detail ? (font_text_width(&font_roboto14, detail) + 8) : 0;
        name_width = (FB_WIDTH - WIDGET_SAFE) - lx - detail_width - ((right_width > 0) ? (right_width + 8) : 0);
        if (name_width > 0) {
            draw_text_fitted(lx, y, name, &font_roboto17, name_width,
                             (row == 0) ? THEME_COLOUR_TEXT : THEME_COLOUR_TEXT_LABEL);
        }
        if (detail) {
            draw_text(lx + name_width + 4, y + 3, detail, &font_roboto14, FONT_ALIGN_LEFT, THEME_COLOUR_TEXT_DIM);
        }
        if (when) {
            draw_text(FB_WIDTH - WIDGET_SAFE, y + 3, when, &font_roboto14, FONT_ALIGN_RIGHT, THEME_COLOUR_TEXT_DIM);
        }
    }
}
