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
 * OpenDMR, app: an APRS station's details (aprs_station.h).
 */

#include <stdio.h>
#include <string.h>

#include "afrs.h"
#include "aprs_station.h"
#include "channel_screen.h"
#include "codeplug.h"
#include "dual_watch.h"
#include "extra_options.h"
#include "lock_screen.h"
#include "radio.h"
#include "last_heard.h"
#include "last_heard_format.h"
#include "list_screen.h"
#include "position.h"
#include "qr_screen.h"
#include "text.h"
#include "vfo_screen.h"
#include "widgets.h"

#define REFRESH_MS   10000 // "3 min" moves on
#define COMPASS_H    80
#define GAP          4
#define BANDWIDTH_25K 0x02 // codeplug_channel_t flag4

static char current[LAST_HEARD_TEXT_SIZE]; // the station shown, by its callsign
static last_heard_entry_t entry;           // its entry (not on the UI task's stack)
static afrs_t afrs;                        // the frequency its comment gives (#453), when has_afrs
static bool has_afrs;

// The station's entry, its place among the list's APRS stations (0 ..) and how many there are; false: gone
static bool find(int *place, int *total)
{
    static last_heard_entry_t e;
    bool found = false;

    *total = 0;
    for (int i = 0; last_heard_get(i, &e); i++) {
        if (e.timeslot != LAST_HEARD_TS_APRS) {
            continue;
        }
        if (!found && (strcmp(e.text, current) == 0)) {
            entry = e;
            has_afrs = afrs_parse(entry.talker_alias, &afrs);
            *place = *total;
            found = true;
        }
        (*total)++;
    }
    return found;
}

// The list's APRS station at place (0 ..) shown instead
static void show(int place)
{
    static last_heard_entry_t e;
    int n = 0;

    for (int i = 0; last_heard_get(i, &e); i++) {
        if ((e.timeslot == LAST_HEARD_TS_APRS) && (n++ == place)) {
            memcpy(current, e.text, sizeof(current));
            return;
        }
    }
}

static void enter(void *arg)
{
    if (arg) {
        strncpy(current, (const char *)arg, sizeof(current) - 1);
        current[sizeof(current) - 1] = 0;
    }
    ui_timer_start(REFRESH_MS);
}

// QSY: the VFO in use set to the station's frequency (FM; the offset, simplex when none given; Tnnn the tone sent,
// Cnnn / Dnnn both ways; a lower case letter narrow), the VFO screen shown. Saved at power off as any VFO change
static void qsy(void)
{
    int n = vfo_screen_current();
    codeplug_channel_t *v = vfo_screen_vfo(n);
    uint8_t old_mode = v->mode;
    bool both = (afrs.tone_kind == 'C') || (afrs.tone_kind == 'D');
    bool sent = both || (afrs.tone_kind == 'T');

    v->mode = CODEPLUG_MODE_FM;
    vfo_screen_step_mode_changed(v, old_mode);
    v->rx_freq = afrs.rx;
    v->tx_freq = (uint32_t)((int32_t)afrs.rx + (afrs.has_offset ? afrs.offset : 0));
    v->tx_tone = sent ? afrs.tone : CODEPLUG_CSS_NONE;
    v->rx_tone = both ? afrs.tone : CODEPLUG_CSS_NONE;
    if (afrs.narrow) {
        v->flag4 &= (uint8_t)~BANDWIDTH_25K;
    }
    vfo_screen_mark_changed(n);
    dual_watch_paths_changed();
    vfo_screen_show();
}

// The menu key's list: the position as a QR code, QSY to the frequency (its value)
static void action_format(char *buffer, size_t size)
{
    buffer[0] = '\0';
    (void)size;
}

static void qr_select(void)
{
    ui_pop(); // back from the code: the station
    qr_screen_open(entry.text, entry.latitude_e5, entry.longitude_e5, ICONS_APRS); // its position for a phone
}

static void qsy_format(char *buffer, size_t size)
{
    snprintf(buffer, size, "%lu.%03lu", (unsigned long)(afrs.rx / 100000), (unsigned long)((afrs.rx / 100) % 1000));
}

static const ui_custom_t qr_action = {.format = action_format, .select = qr_select};
static const ui_custom_t qsy_action = {.format = qsy_format, .select = qsy};

static const ui_item_t menu_items[] = {
    {TEXT_POSITION_QR, ICONS_COUNT, UI_ITEM_CUSTOM, &qr_action, NULL},
    {TEXT_QSY, ICONS_COUNT, UI_ITEM_CUSTOM, &qsy_action, NULL},
};
static const ui_list_t menu_both = {.title = TEXT_APRS, .items = menu_items, .count = 2};
static const ui_list_t menu_qsy = {.title = TEXT_APRS, .items = &menu_items[1], .count = 1}; // no position

static bool handle(const ui_event_t *ev)
{
    int place = 0;
    int total = 0;

    if (ev->type == UI_EVENT_TIMER) {
        ui_timer_start(REFRESH_MS);
        return true;
    }
    if (ev->type == UI_EVENT_DATA) {
        return (ev->what & (UI_DATA_LAST_HEARD | UI_DATA_GPS)) != 0; // a new packet, our position
    }
    if ((ev->type == UI_EVENT_KEY_PRESS) || (ev->type == UI_EVENT_KEY_REPEAT)) {
        if (((ev->key == UI_KEY_UP) || (ev->key == UI_KEY_DOWN)) && find(&place, &total)) {
            int next = place + ((ev->key == UI_KEY_UP) ? -1 : 1);

            if ((next >= 0) && (next < total)) {
                show(next);
            }
            return true;
        }
    }
    if ((ev->type == UI_EVENT_KEY_PRESS) && (ev->key == UI_KEY_GREEN) && find(&place, &total)) {
        if (has_afrs) { // a frequency given: a list, QSY only on purpose
            ui_push(&list_screen, (void *)(entry.has_location ? &menu_both : &menu_qsy));
        } else if (entry.has_location) {
            qr_screen_open(entry.text, entry.latitude_e5, entry.longitude_e5, ICONS_APRS); // its position for a phone
        }
        return true;
    }
    list_handle_back(ev);
    return false;
}

static void draw(void)
{
    int place = 0;
    int total = 0;
    char position[16];
    char value[40];
    int32_t y = LIST_VIEW_TOP;
    uint32_t metres;
    uint16_t bearing;

    if (!find(&place, &total)) {
        bars_draw_keys(NULL, text(TEXT_UI_BACK)); // gone from the list (cleared, or pushed out)
        bars_draw_title(current, NULL);
        list_view_draw_text(text(TEXT_LIST_EMPTY), NULL, THEME_COLOUR_TEXT_DIM);
        return;
    }
    snprintf(position, sizeof(position), "%d/%d", place + 1, total);
    bars_draw_title(current, position);
    bars_draw_keys(has_afrs ? text(TEXT_MENU) : (entry.has_location ? "QR" : NULL), text(TEXT_UI_BACK));

    if (entry.has_location && position_from_own(entry.latitude_e5, entry.longitude_e5, &metres, &bearing)) {
        char distance[16];

        position_format_metres(distance, sizeof(distance), metres, false);
        snprintf(value, sizeof(value), "%s  %u\xC2\xB0", position_direction(bearing), (unsigned)bearing); // "SE  135°"
        compass_card_draw(y, COMPASS_H, bearing, distance, value);
        y += COMPASS_H + GAP;
    }

    list_view_row_t row = {.icon = ICONS_COUNT};

    last_heard_format_elapsed(&entry, ui_frame_ms(), value, sizeof(value));
    row.name = text(TEXT_APRS_HEARD);
    row.value = value;
    list_view_draw_row_at(y, &row, true);
    y += LIST_VIEW_ROW_HEIGHT;
    if (entry.has_location) {
        position_format_coordinates(value, sizeof(value), entry.latitude_e5, entry.longitude_e5, true);
        row.name = text(TEXT_LOCATION);
        list_view_draw_row_at(y, &row, true);
        y += LIST_VIEW_ROW_HEIGHT;
        position_locator(value, entry.latitude_e5, entry.longitude_e5);
        row.name = text(TEXT_UI_GRID);
        list_view_draw_row_at(y, &row, true);
        y += LIST_VIEW_ROW_HEIGHT;
    }
    if (has_afrs) { // "439.440 T107.2 -5M" (#453)
        afrs_format(&afrs, text(TEXT_AFRS_NO_OFFSET), value, sizeof(value));
        row.name = text(TEXT_CAL_FREQUENCY);
        list_view_draw_row_at(y, &row, true);
        y += LIST_VIEW_ROW_HEIGHT;
    }
    if (entry.talker_alias[0]) { // its comment or status
        note_card_draw(y + GAP, WIDGET_BOTTOM_BAR_TOP - GAP, entry.talker_alias);
    }
}

// An APRS station's banner (aprs_heard.c): its page, from the banner's menu key, or automatic with the popup option
// Page: then only over the home screens (the channel, VFO and dual watch; not in a menu or while transmitting). A
// page shown already shows the station instead.
static bool banner_open(const char *call, bool automatic)
{
    const ui_screen_t *top = ui_top_screen();
    bool home = (top == &channel_screen) || (top == &vfo_screen) || (top == &dual_watch_screen);

    if (lock_screen_is_keypad_locked() || (automatic && (radio_is_transmitting() ||
                                                         !(home || (top == &aprs_station_screen))))) {
        return false;
    }
    if (top == &aprs_station_screen) {
        strncpy(current, call, sizeof(current) - 1);
        current[sizeof(current) - 1] = 0;
        ui_redraw();
    } else {
        ui_push_titled(&aprs_station_screen, (void *)call, ICONS_APRS);
    }
    return true;
}

void aprs_station_init(void)
{
    ui_set_banner_action(banner_open);
}

const ui_screen_t aprs_station_screen = {
    .enter = enter,
    .handle = handle,
    .draw = draw,
};
