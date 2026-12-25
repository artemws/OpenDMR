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
 * OpenDMR, screen: SSTV (#662). The receive view: the image of the received slot fitted over the card (the last one
 * dimmed while waiting, with its time and mode; the one coming row by row, a white line under the rows in), the card
 * under a line with the receiver's state (waiting, receiving: the mode, the frames, the sync, the tone's offset, the signal). The
 * knob opens the zoom view: the original from the flash fitted, 1:1 or 2:1 (knob), moved with the arrows, a map of the
 * whole in its corner. The PTT opens the send view (the image the CPS loaded, else the one received), the PTT there
 * sends it, the back key or the PTT stops it. The menu key: view, send either image, the receiver, its beep.
 * The receiver runs while the page is open (sstv_rx_want()); from a satellite's pass the Doppler goes on.
 */

#include <stdio.h>
#include <string.h>
#include "util.h"
#include "widgets.h"
#include "draw.h"
#include "paint.h"
#include "fonts.h"
#include "codeplug.h"
#include "datetime.h"
#include "extra_options.h"
#include "settings.h"
#include "list_screen.h"
#include "lock_screen.h"
#include "radio.h"
#include "sound.h"
#include "tones.h"
#include "satellite_screen.h"
#include "sstv_rx.h"
#include "sstv_tx.h"
#include "sstv_store.h"
#include "sstv_view.h"
#include "sstv_screen.h"

#define REFRESH_MS   200
#define TRACK_TICKS  5   // the satellite's Doppler every second (the receiver retuned)
#define SHIFT_TICKS  2   // sending: the uplink checked every 0.4 s
#define UPLINK_10HZ  100 // sending: the uplink moved once 1 kHz off (each move drops the carrier 0.35 ms; an FM
                         // carrier off by some kHz only shifts the satellite's audio by DC, the tones stay)
#define FLAG4_WIDE   0x02
#define KEY_IMAGE    0x5357 // fb_hash_key() kind of an image row
#define BOX_RGB      0x1E2630 // the image box where no image is
#define DIM          140    // of 256: the last image while waiting
#define MARK_RGB     0xFFD200 // the zoom view's map: the part shown

// The receive view's image box and the state under it
#define RX_BOX_Y  58
#define RX_BOX_W  220
#define RX_BOX_H  165
#define CARD_Y0   227
#define CARD_Y1   286
#define CARD_X    WIDGET_SAFE
#define CARD_W    (FB_WIDTH - (2 * WIDGET_SAFE))
// The zoom view: between the status bar and the hint bar
#define ZOOM_Y    WIDGET_MAIN_TOP
#define ZOOM_H    (WIDGET_HINT_BAR_TOP - WIDGET_MAIN_TOP)
#define MAP_W     64
#define MAP_X     (FB_WIDTH - 8 - MAP_W)
#define MAP_Y     (ZOOM_Y + 6)
#define ZOOMS     3   // fit, 1:1, 2:1
#define PAN_STEP  48
// The send views' thumbnail and the rows under it
#define THUMB_Y   60
#define THUMB_W   150
#define THUMB_H   116
#define SEND_Y0   184
#define SEND_Y1   284
#define ROW_PITCH 23

typedef enum { VIEW_RX, VIEW_ZOOM, VIEW_CONFIRM, VIEW_SENDING } view_t;

// An image as shown: a slot, its mode, the frames there
typedef struct {
    int slot;
    const sstv_mode_info *m;
    int avail;
    uint32_t gen; // changes when the slot holds another image (the rows' keys)
    bool dim;
} shown_t;

static view_t view;
static bool from_satellite;
static bool rx_on;             // the menu's switch: the receiver while the page is open
static int zoom;               // 0 fit, 1 1:1, 2 2:1
static int32_t pan_x;          // the zoom view's top left, in the shown image's pixels
static int32_t pan_y;
static int send_slot;
static int ticks;
static sstv_rx_status_t rx;
static sstv_tx_status_t tx;
static sstv_rx_state rx_was;
static sstv_slot_info info[SSTV_SLOTS];
static bool info_read[SSTV_SLOTS];
static uint32_t slot_gen[SSTV_SLOTS];
static bool sending;
static uint8_t rgb[FB_WIDTH * 3];
static uint16_t row[FB_WIDTH];

static void read_info(int slot)
{
    if (!sstv_store_info(slot, &info[slot])) {
        info[slot].valid = false;
    }
    info_read[slot] = true;
    slot_gen[slot]++;
}

static bool slot_has_image(int slot)
{
    if (!info_read[slot]) {
        read_info(slot);
    }
    return info[slot].valid && (info[slot].written > 0);
}

// The received slot as shown now: the image coming (its frames as they are stored), else the slot's
static bool rx_shown(shown_t *s)
{
    memset(s, 0, sizeof(*s));
    s->slot = SSTV_SLOT_RX;
    if (rx.state == SSTV_RX_RECEIVING) {
        s->m = sstv_mode_get(rx.mode);
        s->avail = rx.stored;
        s->gen = (rx.images << 8) | 1u;
        return s->m != NULL;
    }
    if (!slot_has_image(SSTV_SLOT_RX)) {
        return false;
    }
    s->m = sstv_mode_get(info[SSTV_SLOT_RX].mode);
    s->avail = info[SSTV_SLOT_RX].written;
    s->gen = slot_gen[SSTV_SLOT_RX] << 8;
    return s->m != NULL;
}

static bool slot_shown(int slot, shown_t *s)
{
    if (slot == SSTV_SLOT_RX) {
        return rx_shown(s);
    }
    memset(s, 0, sizeof(*s));
    s->slot = slot;
    if (!slot_has_image(slot)) {
        return false;
    }
    s->m = sstv_mode_get(info[slot].mode);
    s->avail = info[slot].written;
    s->gen = (slot_gen[slot] << 8) | 2u;
    return s->m != NULL;
}

// Rows of a line there: 0 none, 1 its frame, 2 with Robot 36's pair (its colour)
static int line_present(const shown_t *s, int line)
{
    int frame = line / s->m->lines_frame;

    if (frame >= s->avail) {
        return 0;
    }
    return ((s->m->colour == SSTV_COLOUR_ROBOT36) && ((frame ^ 1) < s->avail)) ? 2 : 1;
}

// The scale fitting the image into w x h (Q8: screen pixels an image pixel, the mode's aspect)
static uint32_t fit_scale(const sstv_mode_info *m, int32_t w, int32_t h)
{
    return MIN(((uint32_t)w << 8) / m->aspect_cols, ((uint32_t)h << 8) / m->lines);
}

// The image at scale into the box: its top left pixel (ox, oy) of the scaled image at the box's top left (or centred
// when smaller); the rest of the box dark. Rows not there yet dark. Each row's key from what it shows: rows are read
// from the flash only when they changed.
static void draw_image(const shown_t *s, int32_t bx, int32_t by, int32_t bw, int32_t bh, int32_t ox, int32_t oy,
                       uint32_t scale)
{
    const sstv_mode_info *m = s->m;
    int32_t iw = (int32_t)((m->aspect_cols * scale) >> 8);
    int32_t ih = (int32_t)((m->lines * scale) >> 8);
    int32_t left = (iw < bw) ? (bx + ((bw - iw) / 2)) : (bx - ox);
    int32_t top = (ih < bh) ? (by + ((bh - ih) / 2)) : (by - oy);
    int32_t x0 = MAX(left, bx);
    int32_t x1 = MIN(left + iw, bx + bw);
    int32_t y0 = MAX(top, by);
    int32_t y1 = MIN(top + ih, by + bh);
    uint32_t step = (65536u * m->cols) / (scale * m->aspect_cols); // Q8 columns a screen pixel
    uint32_t start = (uint32_t)(x0 - left) * step;
    int count = (int)(x1 - x0);
    uint16_t dark = paint_rgb(BOX_RGB);

    fb_fill(bx, by, bx + bw, by + bh, dark);
    if ((count <= 0) || (y0 >= y1)) {
        return;
    }
    for (int32_t y = y0; y < y1; y++) {
        int line = (int)((((uint32_t)(y - top)) << 8) / scale);
        int present;

        if (line >= m->lines) {
            break;
        }
        present = line_present(s, line);
        if (present == 0) {
            continue; // dark
        }
        if (fb_hashing()) {
            fb_hash_rect(x0, y, x1, y + 1,
                         fb_hash_key(KEY_IMAGE, line | (present << 16) | (s->slot << 20), (int32_t)start,
                                     (int32_t)step, x0 | (count << 16), s->gen ^ (s->dim ? 0x80000000u : 0)));
            continue;
        }
        if (!fb_window_rows(y, y + 1) ||
            !sstv_view_line(s->slot, m, s->avail, line, start, step, count, rgb)) {
            continue;
        }
        for (int i = 0; i < count; i++) {
            uint32_t r = rgb[3 * i];
            uint32_t g = rgb[(3 * i) + 1];
            uint32_t b = rgb[(3 * i) + 2];

            if (s->dim) {
                r = (r * DIM) >> 8;
                g = (g * DIM) >> 8;
                b = (b * DIM) >> 8;
            }
            row[i] = paint_rgb((r << 16) | (g << 8) | b);
        }
        fb_draw_row(x0, y, row, count);
    }
}

// The image fitted into a box, its frame around it; its rect (for marks over it)
static void draw_fitted(const shown_t *s, int32_t bx, int32_t by, int32_t bw, int32_t bh, bool frame, int32_t *top,
                        int32_t *height, uint32_t *scale)
{
    uint32_t sc = fit_scale(s->m, bw, bh);
    int32_t iw = (int32_t)((s->m->aspect_cols * sc) >> 8);
    int32_t ih = (int32_t)((s->m->lines * sc) >> 8);
    int32_t x = bx + ((bw - iw) / 2);
    int32_t y = by + ((bh - ih) / 2);

    if (frame) {
        uint16_t line = theme_colour(THEME_COLOUR_LINE);

        fb_fill(x - 1, y - 1, x + iw + 1, y, line);
        fb_fill(x - 1, y + ih, x + iw + 1, y + ih + 1, line);
        fb_fill(x - 1, y, x, y + ih, line);
        fb_fill(x + iw, y, x + iw + 1, y + ih, line);
    }
    draw_image(s, x, y, iw, ih, 0, 0, sc);
    *top = y;
    *height = ih;
    *scale = sc;
}

static void format_freq(char *out, size_t size)
{
    codeplug_channel_t ch;

    if (!radio_get_channel(&ch)) {
        out[0] = '\0';
        return;
    }
    if ((ch.rx_freq % 100u) == 0) {
        snprintf(out, size, "%lu.%03lu", (unsigned long)(ch.rx_freq / 100000u),
                 (unsigned long)((ch.rx_freq / 100u) % 1000u));
    } else {
        snprintf(out, size, "%lu.%05lu", (unsigned long)(ch.rx_freq / 100000u), (unsigned long)(ch.rx_freq % 100000u));
    }
}

static bool channel_is_fm(codeplug_channel_t *ch)
{
    return radio_get_channel(ch) && (ch->mode == CODEPLUG_MODE_FM);
}

static void format_duration(char *out, size_t size, uint32_t us)
{
    uint32_t s = (us + 500000u) / 1000000u;

    snprintf(out, size, "%lu:%02lu", (unsigned long)(s / 60u), (unsigned long)(s % 60u));
}

static void draw_status(void)
{
    bars_status_t bar = {0};
    const sstv_mode_info *m = NULL;

    if (view == VIEW_SENDING) {
        bar.state = BARS_TRANSMITTING;
        m = sstv_mode_get(tx.mode);
    } else if (rx.state == SSTV_RX_RECEIVING) {
        bar.state = BARS_RECEIVING;
        m = sstv_mode_get(rx.mode);
    }
    bar.item1 = text(TEXT_SSTV);
    bar.item1_bold = true;
    bar.item2 = (m != NULL) ? m->name : NULL;
    if (view == VIEW_ZOOM) {
        static const char *const names[ZOOMS] = {NULL, "1:1", "2:1"};

        bar.item2 = names[zoom];
    }
    bars_draw_status(&bar);
}

// ---- The receive view ----

// "Last 12:38 PD120": the image in the received slot; false: none
static bool format_last(char *out, size_t size)
{
    char when[8] = "";
    const sstv_slot_info *in = &info[SSTV_SLOT_RX];
    const sstv_mode_info *m;

    if (!slot_has_image(SSTV_SLOT_RX) || ((m = sstv_mode_get(in->mode)) == NULL)) {
        return false;
    }
    if (in->time != 0) {
        datetime_fields_t t;

        datetime_to_fields(in->time + datetime_local_offset(in->time), &t);
        snprintf(when, sizeof(when), "%02u:%02u", t.hour, t.minute);
    }
    snprintf(out, size, "%s %s %s", text(TEXT_SSTV_LAST), when, m->name);
    return true;
}

static void draw_rx_card(bool fm)
{
    char buffer[48];
    char right[16];
    int32_t y = CARD_Y0 + 5;
    theme_colour_t colour = !fm ? THEME_COLOUR_WARNING
                            : (rx.state == SSTV_RX_RECEIVING) ? THEME_COLOUR_RX
                                                              : THEME_COLOUR_ACCENT;

    separator_draw(CARD_X, CARD_Y0, CARD_W);
    if (!fm) {
        draw_text_fitted(CARD_X, CARD_Y0 + 20, text(TEXT_SSTV_NEED_FM), &font_roboto17, CARD_W,
                         THEME_COLOUR_WARNING);
        return;
    }
    snprintf(right, sizeof(right), "%d dBm", radio_signal_dbm());
    if (rx.state == SSTV_RX_RECEIVING) {
        const sstv_mode_info *m = sstv_mode_get(rx.mode);
        snprintf(buffer, sizeof(buffer), "%s  %s", (m != NULL) ? m->name : "?", text(TEXT_SSTV_RECEIVING));
        draw_text_fitted(CARD_X, y + 3, buffer, &font_roboto14, CARD_W - 64, colour);
        snprintf(buffer, sizeof(buffer), "%u/%u", rx.decoded, rx.frames);
        draw_text(CARD_X + CARD_W, y + 3, buffer, &font_roboto14, FONT_ALIGN_RIGHT, THEME_COLOUR_TEXT_LABEL);
        level_bar_draw(CARD_X, y + 29, CARD_W, 6, (rx.frames != 0) ? ((rx.decoded * 100) / rx.frames) : 0,
                       THEME_COLOUR_RX);
        snprintf(buffer, sizeof(buffer), "%s %u%%  %s %+d Hz", text(TEXT_SSTV_SYNC), rx.sync, text(TEXT_SSTV_OFFSET),
                 rx.offset);
        draw_text_fitted(CARD_X, y + 38, buffer, &font_roboto12, CARD_W - 56, THEME_COLOUR_TEXT_DIM);
        draw_text(CARD_X + CARD_W, y + 38, right, &font_roboto12, FONT_ALIGN_RIGHT, THEME_COLOUR_TEXT_DIM);
        return;
    }
    if (!rx_on || (rx.state == SSTV_RX_OFF)) {
        snprintf(buffer, sizeof(buffer), "%s: %s", text(TEXT_SSTV_RX_ON), text(TEXT_OFF));
        draw_text_fitted(CARD_X, y + 3, buffer, &font_roboto14, CARD_W, THEME_COLOUR_TEXT_DIM);
    } else {
        draw_text_fitted(CARD_X, y + 3, text(TEXT_SSTV_WAITING), &font_roboto14, CARD_W, colour);
    }
    if (!format_last(buffer, sizeof(buffer))) {
        snprintf(buffer, sizeof(buffer), "%s", text(TEXT_SSTV_ANY_MODE));
    }
    draw_text_fitted(CARD_X, y + 33, buffer, &font_roboto12, CARD_W - 60, THEME_COLOUR_TEXT_DIM);
    draw_text(CARD_X + CARD_W, y + 33, right, &font_roboto12, FONT_ALIGN_RIGHT, THEME_COLOUR_TEXT_DIM);
}

static void draw_rx(void)
{
    char freq[16];
    codeplug_channel_t ch;
    bool fm = channel_is_fm(&ch);
    shown_t s;
    const int32_t bx = (FB_WIDTH - RX_BOX_W) / 2;

    format_freq(freq, sizeof(freq));
    header_line_draw(HEADER_LINE_Y, text(TEXT_SSTV_RECEIVE), freq);
    if (rx_shown(&s)) {
        int32_t top;
        int32_t height;
        uint32_t scale;

        s.dim = (rx.state != SSTV_RX_RECEIVING);
        draw_fitted(&s, bx, RX_BOX_Y, RX_BOX_W, RX_BOX_H, false, &top, &height, &scale);
        if (rx.state == SSTV_RX_RECEIVING) {
            int32_t y = top + (int32_t)(((uint32_t)(s.avail * s.m->lines_frame) * scale) >> 8);

            if (y < top + height) {
                fb_fill(bx, y, bx + RX_BOX_W, y + 1, theme_colour(THEME_COLOUR_WHITE));
            }
        }
    } else {
        fb_fill(bx, RX_BOX_Y, bx + RX_BOX_W, RX_BOX_Y + RX_BOX_H, paint_rgb(BOX_RGB));
    }
    draw_rx_card(fm);

    bars_hint_t menu = {BARS_KEY_MENU, text(TEXT_MENU), 0};
    bars_hint_t knob = {BARS_KEY_KNOB, text(TEXT_SSTV_ZOOM), 0};
    bars_hint_t back = {BARS_KEY_BACK, text(TEXT_UI_BACK), 0};

    bars_draw_hints(&menu, &knob, &back);
}

// ---- The zoom view ----

static uint32_t zoom_scale(const sstv_mode_info *m)
{
    return (zoom == 0) ? fit_scale(m, FB_WIDTH, ZOOM_H) : ((uint32_t)zoom << 8);
}

static void clamp_pan(const sstv_mode_info *m)
{
    uint32_t sc = zoom_scale(m);
    int32_t iw = (int32_t)((m->aspect_cols * sc) >> 8);
    int32_t ih = (int32_t)((m->lines * sc) >> 8);

    pan_x = CLAMP(pan_x, 0, MAX(0, iw - FB_WIDTH));
    pan_y = CLAMP(pan_y, 0, MAX(0, ih - ZOOM_H));
}

static void set_zoom(int z)
{
    shown_t s;

    if (!rx_shown(&s)) {
        zoom = z;
        return;
    }
    uint32_t old = zoom_scale(s.m);
    int32_t cx = pan_x + (FB_WIDTH / 2);
    int32_t cy = pan_y + (ZOOM_H / 2);

    zoom = z;
    uint32_t sc = zoom_scale(s.m);

    pan_x = (int32_t)(((int64_t)cx * sc) / old) - (FB_WIDTH / 2);
    pan_y = (int32_t)(((int64_t)cy * sc) / old) - (ZOOM_H / 2);
    clamp_pan(s.m);
}

static void draw_zoom(void)
{
    shown_t s;

    if (!rx_shown(&s)) {
        fb_fill(0, ZOOM_Y, FB_WIDTH, ZOOM_Y + ZOOM_H, paint_rgb(BOX_RGB));
        draw_text(FB_WIDTH / 2, ZOOM_Y + (ZOOM_H / 2) - 10, text(TEXT_SSTV_NO_IMAGE), &font_roboto17,
                  FONT_ALIGN_CENTER, THEME_COLOUR_WHITE);
    } else {
        uint32_t sc = zoom_scale(s.m);
        int32_t iw = (int32_t)((s.m->aspect_cols * sc) >> 8);
        int32_t ih = (int32_t)((s.m->lines * sc) >> 8);

        clamp_pan(s.m);
        draw_image(&s, 0, ZOOM_Y, FB_WIDTH, ZOOM_H, pan_x, pan_y, sc);
        // the map: the whole image, the part shown marked
        if ((iw > FB_WIDTH) || (ih > ZOOM_H)) {
            uint32_t msc = fit_scale(s.m, MAP_W, MAP_W);
            int32_t mw = (int32_t)((s.m->aspect_cols * msc) >> 8);
            int32_t mh = (int32_t)((s.m->lines * msc) >> 8);
            int32_t rx0 = MAP_X + ((pan_x * mw) / iw);
            int32_t ry0 = MAP_Y + ((pan_y * mh) / ih);
            int32_t rx1 = MAP_X + (((pan_x + MIN(iw, FB_WIDTH)) * mw) / iw);
            int32_t ry1 = MAP_Y + (((pan_y + MIN(ih, ZOOM_H)) * mh) / ih);
            uint16_t mark = paint_rgb(MARK_RGB);

            fb_fill(MAP_X - 2, MAP_Y - 2, MAP_X + mw + 2, MAP_Y + mh + 2, theme_colour(THEME_COLOUR_WHITE));
            draw_image(&s, MAP_X, MAP_Y, mw, mh, 0, 0, msc);
            fb_fill(rx0, ry0, rx1, ry0 + 2, mark);
            fb_fill(rx0, ry1 - 2, rx1, ry1, mark);
            fb_fill(rx0, ry0, rx0 + 2, ry1, mark);
            fb_fill(rx1 - 2, ry0, rx1, ry1, mark);
        }
    }

    bars_hint_t knob = {BARS_KEY_KNOB, text(TEXT_SSTV_ZOOM), 0};
    bars_hint_t arrows = {BARS_KEY_ARROWS, text(TEXT_UI_MOVE), 0};
    bars_hint_t back = {BARS_KEY_BACK, text(TEXT_UI_BACK), 0};

    bars_draw_hints(&knob, &arrows, &back);
}

// ---- The send views ----

static void draw_send_row(int i, const char *label, const char *value)
{
    int32_t y = SEND_Y0 + 6 + (i * ROW_PITCH);

    draw_text(CARD_X, y, label, &font_roboto14, FONT_ALIGN_LEFT, THEME_COLOUR_TEXT_LABEL);
    draw_text_fitted(CARD_X + 70, y, value, &font_roboto14, CARD_W - 70, THEME_COLOUR_TEXT);
}

static void draw_send(void)
{
    char freq[16];
    char buffer[40];
    char tone[16];
    codeplug_channel_t ch;
    bool fm = channel_is_fm(&ch);
    shown_t s;
    bool has = slot_shown(send_slot, &s);
    int32_t top = 0;
    int32_t height = 0;
    uint32_t scale = 256;

    format_freq(freq, sizeof(freq));
    header_line_draw(HEADER_LINE_Y, text(TEXT_SSTV_SEND), freq);
    if (has) {
        draw_fitted(&s, (FB_WIDTH - THUMB_W) / 2, THUMB_Y, THUMB_W, THUMB_H, true, &top, &height, &scale);
    }

    if (view == VIEW_SENDING) {
        const sstv_mode_info *m = sstv_mode_get(tx.mode);
        int32_t y = SEND_Y0 + 6;

        if (has) {
            int32_t ly = top + (int32_t)(((uint32_t)(tx.sent * s.m->lines_frame) * scale) >> 8);

            if (ly < top + height) {
                fb_fill((FB_WIDTH - THUMB_W) / 2, ly, (FB_WIDTH + THUMB_W) / 2, ly + 2, theme_colour(THEME_COLOUR_TX));
            }
        }
        separator_draw(CARD_X, SEND_Y0, CARD_W);
        draw_text(CARD_X, y + 3, text(TEXT_SSTV_SENDING), &font_roboto14, FONT_ALIGN_LEFT, THEME_COLOUR_TX);
        snprintf(buffer, sizeof(buffer), "%u/%u", tx.sent, tx.frames);
        draw_text(CARD_X + CARD_W, y + 3, buffer, &font_roboto14, FONT_ALIGN_RIGHT, THEME_COLOUR_TEXT_LABEL);
        level_bar_draw(CARD_X, y + 31, CARD_W, 6, (tx.frames != 0) ? ((tx.sent * 100) / tx.frames) : 0,
                       THEME_COLOUR_TX);
        if (m != NULL) {
            char left[12];

            format_duration(left, sizeof(left), (uint32_t)(tx.frames - MIN(tx.sent, tx.frames)) * sstv_frame_us(m));
            snprintf(buffer, sizeof(buffer), "%s   %s %s", m->name, left, text(TEXT_SSTV_LEFT));
            draw_text_fitted(CARD_X, y + 44, buffer, &font_roboto14, CARD_W, THEME_COLOUR_TEXT_LABEL);
        }
        int power = (ch.libre_dmr_power != 0) ? (ch.libre_dmr_power - 1) : settings.tx_power_level;

        draw_text(CARD_X, y + 66, bars_power_label((power < 10) ? power : 9), &font_roboto12, FONT_ALIGN_LEFT,
                  THEME_COLOUR_TEXT_DIM);

        bars_hint_t stop = {BARS_KEY_BACK, text(TEXT_STOP), 0};

        bars_draw_hints(NULL, NULL, &stop);
        return;
    }

    separator_draw(CARD_X, SEND_Y0, CARD_W);
    draw_send_row(0, text(TEXT_SSTV_IMAGE),
                  text((send_slot == SSTV_SLOT_RX) ? TEXT_SSTV_RECEIVED : TEXT_SSTV_LOADED));
    if (!has) {
        draw_send_row(1, "", text(TEXT_SSTV_NO_IMAGE));
    } else {
        draw_send_row(1, text(TEXT_MODE), s.m->name);
        format_duration(buffer, sizeof(buffer), sstv_image_us(s.m));
        draw_send_row(2, text(TEXT_SSTV_DURATION), buffer);
    }
    if (!fm) {
        draw_send_row(3, text(TEXT_APRS_CHANNEL), text(TEXT_SSTV_NEED_FM));
    } else {
        tone[0] = '\0';
        if (ch.tx_tone != CODEPLUG_CSS_NONE) {
            tones_format(ch.tx_tone, tone, sizeof(tone));
        }
        snprintf(buffer, sizeof(buffer), "%s  %s", (ch.flag4 & FLAG4_WIDE) ? "25K" : "12.5K", tone);
        draw_send_row(3, text(TEXT_APRS_CHANNEL), buffer);
    }

    bars_hint_t ptt = {BARS_KEY_PTT, text(TEXT_SMS_SEND), 0};
    bars_hint_t back = {BARS_KEY_BACK, text(TEXT_UI_BACK), 0};

    bars_draw_hints((fm && has) ? &ptt : NULL, NULL, &back);
}

static void draw(void)
{
    draw_status();
    switch (view) {
    case VIEW_ZOOM:
        draw_zoom();
        break;
    case VIEW_CONFIRM:
    case VIEW_SENDING:
        draw_send();
        break;
    default:
        draw_rx();
        break;
    }
}

// ---- Keys, the menu ----

static void open_send(int slot)
{
    send_slot = slot;
    if (!info_read[slot]) {
        read_info(slot);
    }
    view = VIEW_CONFIRM;
}

// The PTT on the receive view: the CPS's image when there is one, else the one received
static void open_send_default(void)
{
    open_send(slot_has_image(SSTV_SLOT_TX) ? SSTV_SLOT_TX : SSTV_SLOT_RX);
}

static void start_send(void)
{
    codeplug_channel_t ch;

    if (lock_screen_refuses_tx() || !slot_has_image(send_slot) || !channel_is_fm(&ch)) {
        return;
    }
    if (sstv_tx_send(send_slot)) {
        sending = true;
        view = VIEW_SENDING;
        sstv_tx_status(&tx);
    }
}

static void action_format(char *buffer, size_t size)
{
    buffer[0] = '\0';
    (void)size;
}

static void view_select(void)
{
    ui_pop();
    zoom = 0;
    pan_x = 0;
    pan_y = 0;
    view = VIEW_ZOOM;
}

static void send_rx_select(void)
{
    ui_pop();
    open_send(SSTV_SLOT_RX);
}

static void send_tx_select(void)
{
    read_info(SSTV_SLOT_TX); // the CPS may have written it meanwhile
    ui_pop();
    open_send(SSTV_SLOT_TX);
}

static void rx_switch_format(char *buffer, size_t size)
{
    snprintf(buffer, size, "%s", text(rx_on ? TEXT_ON : TEXT_OFF));
}

static void rx_switch_change(int direction, uint8_t modifiers)
{
    (void)direction;
    (void)modifiers;
    rx_on = !rx_on;
    sstv_rx_want(SSTV_RX_WHO_SCREEN, rx_on);
}

static void beep_format(char *buffer, size_t size)
{
    snprintf(buffer, size, "%s", text(extra_option(EXTRA_OPTION_SSTV_BEEP_OFF) ? TEXT_OFF : TEXT_ON));
}

static void beep_change(int direction, uint8_t modifiers)
{
    (void)direction;
    (void)modifiers;
    extra_option_set(EXTRA_OPTION_SSTV_BEEP_OFF, !extra_option(EXTRA_OPTION_SSTV_BEEP_OFF));
}

static const ui_custom_t beep_item = {.format = beep_format, .change = beep_change, .is_bool = true};

// Delete the received image: its header erased, the slot reads as empty. Not while an image is coming in (the
// writer's) or one is going out (sending may read this slot).
static void clear_select(void)
{
    bool ok;

    if ((rx.state == SSTV_RX_RECEIVING) || sending || !slot_has_image(SSTV_SLOT_RX)) {
        return;
    }
    ok = sstv_store_clear(SSTV_SLOT_RX);
    info_read[SSTV_SLOT_RX] = false; // read again: empty now
    ui_pop();
    ui_notify(TEXT_SSTV_CLEAR, ok ? TEXT_SSTV_DELETED : TEXT_ERROR, ok ? UI_NOTICE_OK : UI_NOTICE_ERROR, 2000);
}

static const ui_custom_t view_item = {.format = action_format, .select = view_select};
static const ui_custom_t send_rx_item = {.format = action_format, .select = send_rx_select};
static const ui_custom_t send_tx_item = {.format = action_format, .select = send_tx_select};
static const ui_custom_t rx_item = {.format = rx_switch_format, .change = rx_switch_change, .is_bool = true};
static const ui_custom_t clear_item = {.format = action_format, .select = clear_select};

static const ui_item_t menu_items[] = {
    {TEXT_SSTV_VIEW, ICONS_COUNT, UI_ITEM_CUSTOM, &view_item, NULL},
    {TEXT_SSTV_SEND_RECEIVED, ICONS_COUNT, UI_ITEM_CUSTOM, &send_rx_item, NULL},
    {TEXT_SSTV_SEND_LOADED, ICONS_COUNT, UI_ITEM_CUSTOM, &send_tx_item, NULL},
    {TEXT_SSTV_RX_ON, ICONS_COUNT, UI_ITEM_CUSTOM, &rx_item, NULL},
    {TEXT_SSTV_BEEP, ICONS_COUNT, UI_ITEM_CUSTOM, &beep_item, NULL},
    {TEXT_SSTV_CLEAR, ICONS_COUNT, UI_ITEM_CUSTOM, &clear_item, NULL},
};

static const ui_list_t menu = {
    .title = TEXT_SSTV,
    .items = menu_items,
    .count = sizeof(menu_items) / sizeof(menu_items[0]),
};

// The satellite's Doppler: receiving, the channel retuned (the satellite page's); sending, the channel can't change
// until the transmission ends, so the carrier on the air is moved (radio_tx_retune())
static void track(void)
{
    uint32_t on_air = radio_tx_frequency();
    uint32_t hz;

    ticks++;
    if (sstv_tx_running()) {
        if ((ticks >= SHIFT_TICKS) && (on_air != 0) && satellite_screen_tx_hz(&hz)) {
            uint32_t want = (hz + 5u) / 10u;

            ticks = 0;
            if (((want > on_air) ? (want - on_air) : (on_air - want)) >= UPLINK_10HZ) {
                radio_tx_retune(want);
            }
        }
        return;
    }
    if (ticks >= TRACK_TICKS) {
        ticks = 0;
        satellite_screen_track();
    }
}

// The services' state; true: something shown changed
static bool poll(void)
{
    sstv_rx_status_t was = rx;

    sstv_rx_status(&rx);
    sstv_tx_status(&tx);
    if (rx.images != was.images) {
        read_info(SSTV_SLOT_RX); // a new image: its rows' keys new
    }
    if ((rx_was == SSTV_RX_RECEIVING) && (rx.state != SSTV_RX_RECEIVING)) {
        read_info(SSTV_SLOT_RX); // in the flash whole: its time, its frames
        if ((rx.decoded > 0) && !extra_option(EXTRA_OPTION_SSTV_BEEP_OFF)) {
            sound_play(SOUND_SMS);
        }
    }
    rx_was = rx.state;
    if (sending && !sstv_tx_running()) {
        sending = false;
        view = VIEW_RX;
        ui_notify((tx.result == SSTV_TX_DONE) ? TEXT_SSTV_SENT : TEXT_SSTV_NOT_SENT,
                  (tx.result == SSTV_TX_NO_IMAGE) ? TEXT_SSTV_NO_IMAGE
                  : (tx.result == SSTV_TX_REFUSED) ? TEXT_SSTV_NEED_FM
                                                   : TEXT_COUNT,
                  (tx.result == SSTV_TX_DONE) ? UI_NOTICE_OK : UI_NOTICE_ERROR, 2000);
    }
    if (from_satellite) {
        track();
    }
    return true;
}

static void enter(void *arg)
{
    int32_t *started = ui_state();

    if (*started == 0) {
        *started = 1;
        from_satellite = (arg == SSTV_SCREEN_SATELLITE);
        view = VIEW_RX;
        zoom = 0;
        pan_x = 0;
        pan_y = 0;
        rx_on = true;
        sending = sstv_tx_running();
        memset(info_read, 0, sizeof(info_read));
        sstv_rx_status(&rx);
        rx_was = rx.state;
        sstv_rx_want(SSTV_RX_WHO_SCREEN, true);
    }
    poll();
    ui_timer_start(REFRESH_MS);
}

static void leave(void)
{
    if (ui_removing()) {
        sstv_rx_want(SSTV_RX_WHO_SCREEN, false);
        if (sstv_tx_running()) {
            sstv_tx_cancel();
        }
    }
}

static bool handle_zoom(const ui_event_t *ev, bool step)
{
    shown_t s;

    if (ev->type == UI_EVENT_ROTARY) {
        set_zoom(CLAMP(zoom + ev->steps, 0, ZOOMS - 1));
        return true;
    }
    if (!step || !rx_shown(&s)) {
        return false;
    }
    switch (ev->key) {
    case UI_KEY_LEFT:
        pan_x -= PAN_STEP;
        break;
    case UI_KEY_RIGHT:
        pan_x += PAN_STEP;
        break;
    case UI_KEY_UP:
        pan_y -= PAN_STEP;
        break;
    case UI_KEY_DOWN:
        pan_y += PAN_STEP;
        break;
    default:
        return false;
    }
    clamp_pan(s.m);
    return true;
}

static bool handle(const ui_event_t *ev)
{
    bool press = (ev->type == UI_EVENT_KEY_PRESS);
    bool step = press || (ev->type == UI_EVENT_KEY_REPEAT);
    bool back = (ev->type == UI_EVENT_KEY_RELEASE) && (ev->key == UI_KEY_RED) && !ev->long_press;

    if (ev->type == UI_EVENT_TIMER) {
        ui_timer_start(REFRESH_MS);
        return poll();
    }
    if (ev->type == UI_EVENT_DATA) {
        return true;
    }
    if (view == VIEW_SENDING) {
        if ((press && (ev->key == UI_KEY_PTT)) || back) {
            sstv_tx_cancel();
            return true;
        }
        if ((ev->type == UI_EVENT_KEY_LONG) && (ev->key == UI_KEY_RED)) {
            sstv_tx_cancel();
        }
        if (ev->type == UI_EVENT_KEY_LONG) {
            list_handle_back(ev);
        }
        return false;
    }
    if ((view != VIEW_RX) && back) {
        view = VIEW_RX;
        return true;
    }
    if (view == VIEW_ZOOM) {
        if (handle_zoom(ev, step)) {
            return true;
        }
    } else if (view == VIEW_CONFIRM) {
        if (press && (ev->key == UI_KEY_PTT)) {
            start_send();
            return true;
        }
    } else {
        if (press && (ev->key == UI_KEY_GREEN)) {
            ui_push(&list_screen, (void *)&menu);
            return true;
        }
        if (press && (ev->key == UI_KEY_PTT)) {
            open_send_default();
            return true;
        }
        if (ev->type == UI_EVENT_ROTARY) {
            view = VIEW_ZOOM;
            zoom = 0;
            pan_x = 0;
            pan_y = 0;
            set_zoom((ev->steps > 0) ? 1 : 0);
            return true;
        }
    }
    if ((view == VIEW_RX) || !back) {
        list_handle_back(ev);
    }
    return false;
}

const ui_screen_t sstv_screen = {
    .enter = enter,
    .leave = leave,
    .handle = handle,
    .draw = draw,
};
