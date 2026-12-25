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
 * OpenDMR, app: a position as a QR code (qr_screen.h). The code black on white whatever the theme, 2 modules of white
 * around it (enough for phone cameras; the screen around is the rest), as big as fits above its caption: the map and
 * the coordinates. The map changed here is for this time only (the APRS options keep the one it opens with).
 */

#include <stdio.h>
#include <string.h>

#include "draw.h"
#include "extra_options.h"
#include "fonts.h"
#include "framebuffer.h"
#include "list_screen.h"
#include "paint.h"
#include "position.h"
#include "qr.h"
#include "qr_screen.h"
#include "text.h"
#include "widgets.h"

#define QUIET     2  // white modules around the code
#define CAPTION_H 44 // the kind of link and the coordinates under the code

static char callsign[16]; // letters, digits, - and / only: no escaping in the links
static int32_t latitude;
static int32_t longitude;
static uint8_t map; // QR_MAP_x
static qr_code_t code;

static const ui_screen_t qr_screen;

// 1/100000 degree as -12.34567
static void format_e5(char *out, size_t size, int32_t value)
{
    uint32_t magnitude = (uint32_t)((value < 0) ? -value : value);

    snprintf(out, size, "%s%lu.%05lu", ((value < 0) ? "-" : ""), (unsigned long)(magnitude / 100000u),
             (unsigned long)(magnitude % 100000u));
}

text_id_t qr_screen_map_name(uint8_t which)
{
    static const text_id_t NAMES[QR_MAPS] = {TEXT_QR_MAP_GEO, TEXT_QR_MAP_APPLE, TEXT_QR_MAP_GOOGLE, TEXT_QR_MAP_AMAP,
                                             TEXT_QR_MAP_OSM};

    return NAMES[(which < QR_MAPS) ? which : QR_MAP_GEO];
}

// The link of the map (each at most 90 bytes with a 15 character callsign: version 6 holds 106)
static void encode(void)
{
    char lat[16];
    char lon[16];
    char link[128]; // qr_encode() takes up to QR_BYTES_MAX of it

    format_e5(lat, sizeof(lat), latitude);
    format_e5(lon, sizeof(lon), longitude);
    switch (map) {
    case QR_MAP_APPLE:
        snprintf(link, sizeof(link), "https://maps.apple.com/?ll=%s,%s&q=%s", lat, lon, callsign);
        break;
    case QR_MAP_GOOGLE: // no label: Google's links take none
        snprintf(link, sizeof(link), "https://www.google.com/maps/search/?api=1&query=%s,%s", lat, lon);
        break;
    case QR_MAP_AMAP: // longitude first; wgs84: Amap shifts it to its own (GCJ-02) coordinates
        snprintf(link, sizeof(link), "https://uri.amap.com/marker?position=%s,%s&name=%s&coordinate=wgs84", lon, lat,
                 callsign);
        break;
    case QR_MAP_OSM:
        snprintf(link, sizeof(link), "https://www.openstreetmap.org/?mlat=%s&mlon=%s#map=16/%s/%s", lat, lon, lat,
                 lon);
        break;
    default: // RFC 5870; the label in brackets is what Android map apps show on the pin
        snprintf(link, sizeof(link), "geo:%s,%s?q=%s,%s(%s)", lat, lon, lat, lon, callsign);
        break;
    }
    qr_encode(link, &code);
}

void qr_screen_open(const char *call, int32_t latitude_e5, int32_t longitude_e5, uint8_t icon)
{
    int n = 0;

    for (; *call && (n < ((int)sizeof(callsign) - 1)); call++) {
        char c = *call;

        if (((c >= '0') && (c <= '9')) || ((c >= 'A') && (c <= 'Z')) || ((c >= 'a') && (c <= 'z')) || (c == '-') ||
            (c == '/')) {
            callsign[n++] = c;
        }
    }
    callsign[n] = 0;
    latitude = latitude_e5;
    longitude = longitude_e5;
    map = extra_options_qr_map();
    encode();
    ui_push_titled(&qr_screen, NULL, icon);
}

// Maps on (+) or back (-), round
static void step(int maps)
{
    map = (uint8_t)((((map + maps) % (int)QR_MAPS) + (int)QR_MAPS) % (int)QR_MAPS);
    encode();
}

static bool handle(const ui_event_t *ev)
{
    if (((ev->type == UI_EVENT_KEY_PRESS) || (ev->type == UI_EVENT_KEY_REPEAT)) &&
        ((ev->key == UI_KEY_UP) || (ev->key == UI_KEY_DOWN))) {
        step((ev->key == UI_KEY_UP) ? -1 : 1);
        return true;
    }
    if ((ev->type == UI_EVENT_ROTARY) && (ev->steps != 0)) {
        step(ev->steps); // + clockwise: on
        return true;
    }
    list_handle_back(ev);
    return false;
}

static void draw(void)
{
    char value[40];
    const int32_t top = LIST_VIEW_TOP + 4;
    const int32_t room = WIDGET_BOTTOM_BAR_TOP - CAPTION_H - top;
    int32_t modules = code.size + (2 * QUIET);
    int32_t scale = ((room < FB_WIDTH) ? room : FB_WIDTH) / modules;
    int32_t side = modules * scale;
    int32_t x0 = (FB_WIDTH - side) / 2;
    int32_t y0 = top + ((room - side) / 2);
    uint16_t black = paint_rgb(0x000000);

    snprintf(value, sizeof(value), "%d/%u", map + 1, QR_MAPS);
    bars_draw_title(callsign, value);
    bars_draw_hints(&(bars_hint_t){BARS_KEY_ARROWS_KNOB, text(TEXT_QR_MAP), BARS_ARROW_UP | BARS_ARROW_DOWN}, NULL,
                    &(bars_hint_t){BARS_KEY_BACK, text(TEXT_UI_BACK)});
    if (code.size == 0) {
        return;
    }
    paint_fill(x0, y0, side, side, paint_rgb(0xFFFFFF), FB_ALPHA_OPAQUE);
    x0 += QUIET * scale;
    y0 += QUIET * scale;
    for (int y = 0; y < code.size; y++) {
        if (!fb_window_rows(y0 + (y * scale), y0 + ((y + 1) * scale))) {
            continue; // not in the strip drawn now
        }
        for (int x = 0; x < code.size;) { // the dark runs of the row
            int run = 0;

            while (((x + run) < code.size) && qr_dark(&code, x + run, y)) {
                run++;
            }
            if (run) {
                paint_fill(x0 + (x * scale), y0 + (y * scale), run * scale, scale, black, FB_ALPHA_OPAQUE);
            }
            x += run + 1;
        }
    }

    // the caption: the map, then the coordinates
    y0 = WIDGET_BOTTOM_BAR_TOP - CAPTION_H;
    draw_text(FB_WIDTH / 2, y0, text(qr_screen_map_name(map)), &font_roboto17, FONT_ALIGN_CENTER, THEME_COLOUR_TEXT);
    position_format_coordinates(value, sizeof(value), latitude, longitude, true);
    draw_text(FB_WIDTH / 2, y0 + 22, value, &font_roboto14, FONT_ALIGN_CENTER, THEME_COLOUR_TEXT_SECOND);
}

static const ui_screen_t qr_screen = {
    .handle = handle,
    .draw = draw,
};
