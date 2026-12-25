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

#include <stdio.h>
#include <string.h>
#include "widgets.h"
#include "draw.h"
#include "fonts.h"
#include "battery.h"
#include "datetime.h"
#include "settings.h"
#include "gps.h"
#include "aprs_heard.h"
#include "sms.h"
#include "paint.h"
#include "aprs.h"
#include "ui.h"


// The bars of every screen (widgets.h): at the top the status bar or a title, at the bottom the mode's bar or the soft
// keys. The screens give what is on them; where and how it is drawn is decided here, so a change of the bars' design
// is made in this file only.

// What is drawn on the receive colour: white where it shows on it (3:1), else the darker of the theme's background
// and text (a dark theme's green is light)
static theme_colour_t on_receive(void)
{
    if (theme_contrast(THEME_COLOUR_WHITE, THEME_COLOUR_RX) >= 3.0f) {
        return THEME_COLOUR_WHITE;
    }
    return (theme_contrast(THEME_COLOUR_BACKGROUND, THEME_COLOUR_RX) >= theme_contrast(THEME_COLOUR_TEXT, THEME_COLOUR_RX))
               ? THEME_COLOUR_BACKGROUND
               : THEME_COLOUR_TEXT;
}

static bool locked;

void bars_set_locked(bool on)
{
    locked = on;
}

// An unread count on the left as drawn below: its icon and the number (99 at most)
static int32_t badge_width(int count)
{
    char digits[12];

    snprintf(digits, sizeof(digits), "%d", (count > 99) ? 99 : count);
    return ICONS_WIDTH + 2 + font_text_width(&font_roboto17_bold, digits) + 10;
}

// Signal bars on the left, then the items (time slot, colour code); GPS, scan icon, time and battery on the right.
// Receiving: the whole bar green; transmitting: red with "TX" (a line under the band was lost next to a light
// theme's dark band). On those fills one colour for everything on them.
void bars_draw_status(const bars_status_t *data)
{
    const font_t *font = &font_roboto17_bold;
    const int32_t text_y = (WIDGET_STATUS_BAR_HEIGHT - font->line_height) / 2;
    bool transmitting = (data->state == BARS_TRANSMITTING) || (data->state == BARS_WARNING); // white on the fill
    bool receiving = (data->state == BARS_RECEIVING);
    theme_colour_t fill = ((data->state == BARS_WARNING) ? THEME_COLOUR_WARNING
                           : (transmitting ? THEME_COLOUR_TX : (receiving ? THEME_COLOUR_RX : THEME_COLOUR_PANEL)));
    theme_colour_t on = (transmitting ? THEME_COLOUR_WHITE : on_receive());
    theme_colour_t text = ((transmitting || receiving) ? on : THEME_COLOUR_PANEL_TEXT);
    theme_colour_t label = ((transmitting || receiving) ? on : THEME_COLOUR_PANEL_LABEL);
    int32_t x = WIDGET_SAFE;
    char buffer[16];

    if (!fb_window_rows(0, WIDGET_STATUS_BAR_HEIGHT + 2)) {
        return;
    }
    band_draw(0, WIDGET_STATUS_BAR_HEIGHT, theme_colour(fill), true); // the bar only: the 2 rows under it the screen's
    draw_fill_rect(0, WIDGET_STATUS_BAR_HEIGHT, FB_WIDTH, 2, THEME_COLOUR_BACKGROUND);

    // No signal bars: every screen shows its signal itself (the S meters, the dual watch's cards, the FM radio's
    // dBm, the GPS satellites); transmitting: the bar red. The time on the far left (once the clock is set); the
    // battery on the right with its percentage beside it (#414), then the icons: the items on the left only where they
    // fit
    int32_t right = FB_WIDTH - WIDGET_SAFE; // the bezel may hide the edges (widgets.h)
    int percent = battery_percent();
    bool low = battery_is_low();

    bool has_time = datetime_format_local_time(buffer, sizeof(buffer));

    if (has_time) {
        x = font_draw_text(x, text_y, buffer, &font_roboto17, FONT_ALIGN_LEFT, theme_colour(text)) + 12;
    }

    // the percentage left out when only that makes room for the screen's second item ("No fix", a colour code), the
    // battery's outline then in the warning colour when low; the left side measured first, painted last as before
    int unread = sms_unread();
    int stations = aprs_heard_unread();
    bool gps_on = settings_valid() && (settings.gps >= GPS_MODE_ON);
    bool hide_percent = false;

    snprintf(buffer, sizeof(buffer), "%d%%", percent);
    int32_t percent_width = font_text_width(&font_roboto17, buffer) + 8;
    // both items when the room is there (or made by the percentage), else the first alone ("SSTV" beside the badges
    // and the GPS pin)
    int32_t item1_width =
        data->item1 ? font_text_width((data->item1_bold ? &font_roboto17_bold : &font_roboto17), data->item1) : 0;
    int32_t room = right - (30 + 6) - (gps_on ? (ICONS_WIDTH + 4) : 0) - (locked ? (16 + 4) : 0) -
                   (data->scanning ? (ICONS_WIDTH + 4) : 0);
    int32_t end = x + ((unread > 0) ? badge_width(unread) : 0) + ((stations > 0) ? badge_width(stations) : 0) +
                  item1_width;

    if (data->item2) {
        int32_t both = end + (data->item1 ? 10 : 0) + font_text_width(&font_roboto17, data->item2);

        if (both <= room) {
            end = both;
        }
    }
    hide_percent = (end > (room - percent_width)) && (end <= room);

    icons_draw_battery(right - 30, (WIDGET_STATUS_BAR_HEIGHT - 14) / 2, percent, (low ? THEME_COLOUR_WARNING : text),
                       ((low && hide_percent) ? THEME_COLOUR_WARNING : text));
    right -= 30 + 6;

    if (!hide_percent) {
        draw_text(right, text_y, buffer, &font_roboto17, FONT_ALIGN_RIGHT, (low ? THEME_COLOUR_WARNING : label));
        right -= percent_width;
    }

    // the GPS on: its pin, dim while it searches, lit with a fix
    if (gps_on) {
        icons_draw(right - ICONS_WIDTH, (WIDGET_STATUS_BAR_HEIGHT - ICONS_SIZE) / 2, ICONS_LOCATION,
                   (gps_has_fix() ? text : label));
        right -= ICONS_WIDTH + 4;
    }

    // the keypad locked: a padlock in the band's text colour, as the GPS pin and the time (#193: nothing showed it was;
    // the warning colour was too dark on the band)
    if (locked) {
        icons_draw(right - 16, (WIDGET_STATUS_BAR_HEIGHT - ICONS_SIZE) / 2, ICONS_LOCK, text);
        right -= 16 + 4;
    }

    if (data->scanning) {
        icons_draw(right - 18, (WIDGET_STATUS_BAR_HEIGHT - ICONS_SIZE) / 2, ICONS_SCAN, THEME_COLOUR_WARNING);
        right -= ICONS_WIDTH + 4;
    }
    // text messages not read yet: the envelope and how many (sms.h), before the screen's own items
    if (unread > 0) {
        icons_draw(x, (WIDGET_STATUS_BAR_HEIGHT - ICONS_SIZE) / 2, ICONS_MAIL, text);
        x += ICONS_WIDTH + 2;
        snprintf(buffer, sizeof(buffer), "%d", (unread > 99) ? 99 : unread);
        x = font_draw_text(x, text_y, buffer, &font_roboto17_bold, FONT_ALIGN_LEFT, theme_colour(text)) + 10;
    }
    // APRS stations new since the last heard screen was opened: the pin and how many (aprs_heard.h), as the messages
    if (stations > 0) {
        icons_draw(x, (WIDGET_STATUS_BAR_HEIGHT - ICONS_SIZE) / 2, ICONS_APRS, text);
        x += ICONS_WIDTH + 2;
        snprintf(buffer, sizeof(buffer), "%d", (stations > 99) ? 99 : stations);
        x = font_draw_text(x, text_y, buffer, &font_roboto17_bold, FONT_ALIGN_LEFT, theme_colour(text)) + 10;
    }

    if (data->item1 && ((x + item1_width) <= right)) {
        x = font_draw_text(x, text_y, data->item1, (data->item1_bold ? &font_roboto17_bold : &font_roboto17),
                           FONT_ALIGN_LEFT, theme_colour(text)) +
            10;
    }

    if (data->item2 && ((x + font_text_width(&font_roboto17, data->item2)) <= right)) {
        x = font_draw_text(x, text_y, data->item2, &font_roboto17, FONT_ALIGN_LEFT, theme_colour(label)) + 10;
    }
    // the screen's icon after its items (the FM radio's stereo)
    if (data->has_icon && ((x + ICONS_WIDTH) <= right)) {
        icons_draw(x, (WIDGET_STATUS_BAR_HEIGHT - ICONS_SIZE) / 2, data->icon, text);
    }
}

#define MODE_BOX_HEIGHT 22
// "@" while the APRS beaconing is on (SK1 + 1), at the bottom right, before the right-aligned item
static void draw_aprs_mark(int32_t right, int32_t y)
{
    if (aprs_is_active()) {
        draw_text(right, y, "@", &font_roboto17_bold, FONT_ALIGN_RIGHT, THEME_COLOUR_ACCENT);
    }
}

#define BOTTOM_SHADOW_ROWS 4

// The bottom bar raised over the screen: the card's colour, lighter at its top to darker at its foot, its top row lit,
// a soft shadow over the rows above it (drawn after the screen); its text in the screen's text colours
// The bottom bars' band from top down: a soft shadow over it, a light gradient on the cards' face (the mode bar, the
// hint bar)
static void bottom_band(int32_t top)
{
    static const int32_t shadow[BOTTOM_SHADOW_ROWS] = {1, 2, 3, 4}; // of FB_ALPHA_OPAQUE, toward the bar
    uint16_t face = theme_card();
    uint16_t white = paint_rgb(0xFFFFFF);
    uint16_t black = paint_rgb(0x000000);

    for (int32_t i = 0; i < BOTTOM_SHADOW_ROWS; i++) {
        fb_blend_span(0, FB_WIDTH, top - BOTTOM_SHADOW_ROWS + i, black, shadow[i]);
    }
    paint_vgradient(0, top, FB_WIDTH, FB_HEIGHT - top, paint_mix(face, white, 40), paint_mix(face, black, 48));
    fb_blend_span(0, FB_WIDTH, top, white, 6);
}

const char *bars_power_label(int level)
{
    static const char *const labels[] = {"50mW", "500mW", "1W", "2W", "3W", "4W", "5W", "7W", "10W", "+W-"};
    int count = (int)(sizeof(labels) / sizeof(labels[0]));

    return labels[(level < 0) ? 0 : ((level >= count) ? (count - 1) : level)];
}

void bars_draw_mode(const bars_mode_t *data)
{
    const int32_t bar_top = WIDGET_BOTTOM_BAR_TOP + 2;
    const int32_t bar_height = FB_HEIGHT - bar_top;
    const font_t *font = &font_roboto17;
    const int32_t text_y = bar_top + ((bar_height - font->line_height) / 2);
    int32_t x = WIDGET_SAFE;

    if (!fb_window_rows(WIDGET_BOTTOM_BAR_TOP - BOTTOM_SHADOW_ROWS, FB_HEIGHT)) {
        return;
    }
    bottom_band(WIDGET_BOTTOM_BAR_TOP);

    if (data->mode) {
        // the mode on its box (card.c: the accent colour, one width for all modes)
        x = mode_box_draw(x, bar_top + ((bar_height - MODE_BOX_HEIGHT) / 2), MODE_BOX_HEIGHT, data->mode,
                          &font_roboto17_bold) +
            12;
    }

    if (data->item1) {
        int32_t widest = x + font_text_width(font, "500mW") + 12;
        x = font_draw_text(x, text_y, data->item1, font, FONT_ALIGN_LEFT, theme_colour(THEME_COLOUR_TEXT)) + 12;
        if (data->item2_fixed && (x < widest)) {
            x = widest;
        }
    }

    if (data->item2) {
        draw_text(x, text_y, data->item2, font, FONT_ALIGN_LEFT, THEME_COLOUR_TEXT_LABEL);
    }

    int32_t right = FB_WIDTH - WIDGET_MARGIN;

    if (data->right) {
        draw_text(right, text_y, data->right, font, FONT_ALIGN_RIGHT, THEME_COLOUR_TEXT_LABEL);
        right -= font_text_width(font, data->right) + 10;
    }
    draw_aprs_mark(right, text_y);
}

void bars_draw_message(const char *message, theme_colour_t colour)
{
    const int32_t bar_top = WIDGET_BOTTOM_BAR_TOP + 2;
    const font_t *font = &font_roboto17;

    if (!fb_window_rows(WIDGET_BOTTOM_BAR_TOP - BOTTOM_SHADOW_ROWS, FB_HEIGHT)) {
        return;
    }
    bottom_band(WIDGET_BOTTOM_BAR_TOP);
    draw_text(FB_WIDTH / 2, bar_top + ((FB_HEIGHT - bar_top - font->line_height) / 2), message, font,
              FONT_ALIGN_CENTER, colour);
}

void bars_draw_keys(const char *left, const char *right)
{
    bars_hint_t menu = {BARS_KEY_MENU, left};
    bars_hint_t back = {BARS_KEY_BACK, right};

    bars_draw_hints(left ? &menu : NULL, NULL, right ? &back : NULL);
}

#define HINT_MARGIN   8 // the title's and the hint bar's text from the screen's sides
#define HINT_FONT     (&font_roboto17) // what a key does (as Chinese: 17 px, the smallest)
#define HINT_KEY_FONT (&font_roboto17_bold)
#define HINT_KEY_GAP  4  // between a key and what it does
#define HINT_BAR_SHADE 20 // of 256: the hint bar's face from the cards' toward black
#define HINT_MARK_W   16 // the arrows', the knob's and the menu key's marks (as 17 px text)

// The arrows: four small triangles around a centre, those of lit (BARS_ARROW_x; 0: all) in colour, the others dim
static void draw_arrows_lit(int32_t x, int32_t cy, theme_colour_t colour, uint8_t lit)
{
    int32_t cx = x + (HINT_MARK_W / 2);

#define ARROW_COLOUR(bit) (((lit == 0) || (lit & (bit))) ? colour : THEME_COLOUR_OFF)
    for (int32_t d = 0; d < 4; d++) {
        draw_fill_rect(cx - d, cy - 8 + d, (2 * d) + 1, 1, ARROW_COLOUR(BARS_ARROW_UP));
        draw_fill_rect(cx - d, cy + 8 - d, (2 * d) + 1, 1, ARROW_COLOUR(BARS_ARROW_DOWN));
        draw_fill_rect(cx - 8 + d, cy - d, 1, (2 * d) + 1, ARROW_COLOUR(BARS_ARROW_LEFT));
        draw_fill_rect(cx + 8 - d, cy - d, 1, (2 * d) + 1, ARROW_COLOUR(BARS_ARROW_RIGHT));
    }
#undef ARROW_COLOUR
}

static void draw_arrows_mark(int32_t x, int32_t cy, theme_colour_t colour)
{
    draw_arrows_lit(x, cy, colour, 0);
}

// The knob: a ring with a notch at its top
static void draw_knob_mark(int32_t x, int32_t cy, theme_colour_t colour)
{
    int32_t cx = x + (HINT_MARK_W / 2);

    draw_ring(cx, cy, 7 * 4, 7, colour);
    draw_fill_rect(cx - 1, cy - 8, 2, 5, colour);
}

// The menu key: three bars
static void draw_menu_mark(int32_t x, int32_t cy, theme_colour_t colour)
{
    for (int32_t i = -1; i <= 1; i++) {
        draw_fill_rect(x + 1, cy - 1 + (i * 5), HINT_MARK_W - 2, 2, colour);
    }
}

static const char *hint_key_name(bars_key_t key)
{
    if (key == BARS_KEY_PTT) {
        return "PTT";
    }
    return text((key == BARS_KEY_MENU) ? TEXT_MENU : TEXT_UI_BACK);
}

// A key and what it does (the key alone when the two read the same: "Back"); draw false: only its width
static int32_t draw_hint(int32_t x, int32_t text_y, int32_t cy, const bars_hint_t *hint, bool draw)
{
    int32_t start = x;

    if ((hint->key == BARS_KEY_ARROWS_KNOB) || ((hint->key == BARS_KEY_ARROWS) && hint->arrows)) {
        if (draw) { // the arrows (some lit), the knob beside
            draw_arrows_lit(x, cy, THEME_COLOUR_TEXT, hint->arrows);
            if (hint->key == BARS_KEY_ARROWS_KNOB) {
                draw_knob_mark(x + HINT_MARK_W + HINT_KEY_GAP, cy, THEME_COLOUR_TEXT);
            }
        }
        x += HINT_MARK_W + HINT_KEY_GAP + ((hint->key == BARS_KEY_ARROWS_KNOB) ? (HINT_MARK_W + HINT_KEY_GAP) : 0);
    } else if ((hint->key == BARS_KEY_ARROWS) || (hint->key == BARS_KEY_KNOB) || (hint->key == BARS_KEY_MENU)) {
        if (draw) {
            ((hint->key == BARS_KEY_ARROWS) ? draw_arrows_mark
                                            : ((hint->key == BARS_KEY_KNOB) ? draw_knob_mark : draw_menu_mark))(
                x, cy, THEME_COLOUR_TEXT);
        }
        x += HINT_MARK_W + HINT_KEY_GAP;
        if ((hint->key == BARS_KEY_MENU) && (strcmp(hint_key_name(hint->key), hint->action) == 0)) {
            return HINT_MARK_W; // "Menu": the mark says it
        }
    } else {
        const char *name = hint_key_name(hint->key);

        if (draw) {
            draw_text(x, text_y, name, HINT_KEY_FONT, FONT_ALIGN_LEFT, THEME_COLOUR_TEXT);
        }
        x += font_text_width(HINT_KEY_FONT, name);
        if (strcmp(name, hint->action) == 0) {
            return x - start;
        }
        x += HINT_KEY_GAP;
    }
    if (draw) { // on the key's baseline
        draw_text(x, text_y + (HINT_KEY_FONT->ascent - HINT_FONT->ascent), hint->action, HINT_FONT, FONT_ALIGN_LEFT,
                  THEME_COLOUR_TEXT_DIM);
    }
    return x + font_text_width(HINT_FONT, hint->action) - start;
}

void bars_draw_hints(const bars_hint_t *left, const bars_hint_t *middle, const bars_hint_t *right)
{
    const int32_t text_y =
        WIDGET_HINT_BAR_TOP + ((FB_HEIGHT - WIDGET_HINT_BAR_TOP - HINT_KEY_FONT->line_height) / 2) + 1;
    const int32_t cy = WIDGET_HINT_BAR_TOP + ((FB_HEIGHT - WIDGET_HINT_BAR_TOP) / 2) + 1;
    const bars_hint_t *hints[3] = {left, middle, right};
    int32_t widths[3] = {0, 0, 0};
    int32_t room = FB_WIDTH - (2 * HINT_MARGIN);
    int32_t shown = 0;

    if (!fb_window_rows(WIDGET_HINT_BAR_TOP, FB_HEIGHT)) {
        return;
    }
    // a plain face a shade under the cards', a sharp line over it (the mode bar's soft shadow looked blurred here)
    paint_round_rect(0, WIDGET_HINT_BAR_TOP, FB_WIDTH, FB_HEIGHT - WIDGET_HINT_BAR_TOP, 0,
                     paint_mix(theme_card(), paint_rgb(0x000000), HINT_BAR_SHADE), FB_ALPHA_OPAQUE);
    draw_fill_rect(0, WIDGET_HINT_BAR_TOP, FB_WIDTH, 1, THEME_COLOUR_LINE);

    for (int i = 0; i < 3; i++) {
        if (hints[i] && hints[i]->action) {
            widths[i] = draw_hint(0, text_y, cy, hints[i], false);
            room -= widths[i];
            shown++;
        } else {
            hints[i] = NULL;
        }
    }
    // left on the left, right on the right; the middle one with the spaces on its sides the same when all three are
    // there, else centred
    int32_t at[3] = {HINT_MARGIN, (FB_WIDTH - widths[1]) / 2, FB_WIDTH - HINT_MARGIN - widths[2]};
    int32_t edge = hints[2] ? at[2] : (FB_WIDTH - HINT_MARGIN);

    if (shown == 3) {
        at[1] = HINT_MARGIN + widths[0] + (room / 2);
    }
    for (int i = 0; i < 3; i++) {
        if (hints[i]) {
            (void)draw_hint(at[i], text_y, cy, hints[i], true);
        }
    }
    draw_aprs_mark(edge - 10, text_y);
}

#define TITLE_LINE_Y 31 // the line under the title

// The title bar, flat: the title bold on the left, the position dim on the right, a faint line under them
void bars_draw_title(const char *title, const char *position)
{
    const font_t *font = &font_roboto17_bold;
    const int32_t text_y = (TITLE_LINE_Y - font->line_height) / 2;
    int32_t right = FB_WIDTH - HINT_MARGIN;

    if (!fb_window_rows(0, WIDGET_MAIN_TOP)) {
        return;
    }
    draw_fill_rect(0, 0, FB_WIDTH, WIDGET_MAIN_TOP, THEME_COLOUR_BACKGROUND);
    separator_draw(0, TITLE_LINE_Y, FB_WIDTH);

    if (position) {
        draw_text(right, text_y + (font->ascent - font_roboto17.ascent), position, &font_roboto17, FONT_ALIGN_RIGHT,
                  THEME_COLOUR_TEXT_DIM);
        right -= font_text_width(&font_roboto17, position) + 10;
    }
    if (title) {
        draw_text_fitted(HINT_MARGIN, text_y, title, font, right - HINT_MARGIN, THEME_COLOUR_TEXT);
    }
}
