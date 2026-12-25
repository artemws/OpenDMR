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
 * OpenDMR, screen: the last heard list (menuLastHeard.c, DM-32 layout, docs/ui-design.md 5.8). Two-line rows:
 * the caller ("callsign first name"), under it the talk group or the private call and the timeslot (M17, YSF, D-STAR:
 * the mode and the destination), on the right how long ago. A caller whose call carried a position shows the distance and direction from ours after the timeslot
 * (position.c). UP / DOWN move (with SK2: to the first / the last), the left key transmits to that talk group from now
 * on (with SK2: a private call to the caller; a callsign mode's caller: nothing), # held clears the list. Again once a minute (the times) and when the
 * list changes (UI_DATA_LAST_HEARD). Nothing is heard until the DMR receive comes: "List empty".
 * Opened from the APRS menu (arg LAST_HEARD_SCREEN_APRS): the APRS stations only, "Stations heard"; # held clears
 * nothing there (the list is shared with the calls).
 */

#include <stdio.h>
#include <string.h>
#include "widgets.h"
#include "codeplug.h"
#include "systime.h"
#include "last_heard.h"
#include "aprs_heard.h"
#include "last_heard_format.h"
#include "contacts.h"
#include "position.h"
#include "last_heard_screen.h"
#include "aprs_station.h"

#define REFRESH_MS      60000 // the times are in minutes
#define CALLER_SIZE     48
#define SUB_SIZE        48
#define ELAPSED_SIZE    16

static last_heard_entry_t entry; // 80 bytes: not on the UI task stack
static uint32_t own_id;
static int first; // the entry on the top row
static bool only_aprs; // the APRS stations only (the rows: their places among them)
// The caller selected with the keys (or on opening), found again when a call reorders the list (last_heard_find())
static struct {
    bool set; // false: none (the list was empty)
    bool by_callsign;
    uint8_t mode;
    uint32_t id;
    char callsign[LAST_HEARD_TEXT_SIZE];
} chosen;

// The rows: the list's entries, or its APRS stations only
static int row_count(void)
{
    int count = last_heard_count();

    if (!only_aprs) {
        return count;
    }
    int rows = 0;
    for (int i = 0; i < count; i++) {
        rows += (last_heard_get(i, &entry) && (entry.timeslot == LAST_HEARD_TS_APRS)) ? 1 : 0;
    }
    return rows;
}

// row (0: the top) into e; false: no such row
static bool row_get(int row, last_heard_entry_t *e)
{
    if (!only_aprs) {
        return last_heard_get(row, e);
    }
    for (int i = 0; (row >= 0) && last_heard_get(i, e); i++) {
        if ((e->timeslot == LAST_HEARD_TS_APRS) && (row-- == 0)) {
            return true;
        }
    }
    return false;
}

// the row of the list's entry at (last_heard_find()); -1: not shown
static int row_of(int at)
{
    if (!only_aprs || (at < 0)) {
        return at;
    }
    int row = 0;
    for (int i = 0; i < at; i++) {
        row += (last_heard_get(i, &entry) && (entry.timeslot == LAST_HEARD_TS_APRS)) ? 1 : 0;
    }
    return (last_heard_get(at, &entry) && (entry.timeslot == LAST_HEARD_TS_APRS)) ? row : -1;
}

// The selection inside the list, and on the rows
static void clamp(int32_t *selected)
{
    int count = row_count();

    if (*selected >= count) {
        *selected = (count > 0) ? (count - 1) : 0;
    }
    if (*selected < first) {
        first = *selected;
    } else if (*selected >= (first + LIST_VIEW_ROWS2)) {
        first = *selected - (LIST_VIEW_ROWS2 - 1);
    }
}

// The selection moved: clamped, and its caller kept to follow it
static void pick(int32_t *selected)
{
    clamp(selected);
    chosen.set = row_get(*selected, &entry);
    chosen.by_callsign = last_heard_is_callsign(&entry);
    chosen.mode = entry.timeslot;
    chosen.id = entry.id;
    memcpy(chosen.callsign, entry.text, sizeof(chosen.callsign));
}

static void enter(void *arg)
{
    only_aprs = (arg == LAST_HEARD_SCREEN_APRS);
    own_id = codeplug_get_dmr_id();
    aprs_heard_seen(); // the new APRS stations looked at: the status bar's count goes
    pick(ui_state());
    ui_timer_start(REFRESH_MS);
}

static void select_for_tx(int32_t selected, bool private_call)
{
    if (!row_get(selected, &entry) || last_heard_is_callsign(&entry)) {
        return;
    }

    uint32_t id = private_call ? entry.id : entry.tg_or_pc;
    bool pc = private_call || ((entry.tg_or_pc >> 24) == LAST_HEARD_PC_FLAG);

    contacts_set_tx(id, pc, ((entry.timeslot <= 1) ? (entry.timeslot + 1) : 0));
    ui_home();
}

static bool handle(const ui_event_t *ev)
{
    int32_t *selected = ui_state();
    int count = row_count();
    bool sk2 = (ev->modifiers & UI_MODIFIER_SK2) != 0;

    if (ev->type == UI_EVENT_TIMER) {
        ui_timer_start(REFRESH_MS);
        return true;
    }
    if (ev->type == UI_EVENT_DATA) {
        if (ev->what & UI_DATA_LAST_HEARD) {
            // a call moves its caller to the top: the selection stays on its caller, so OK takes the one shown
            if (chosen.set) {
                int at = row_of(last_heard_find(chosen.id, chosen.mode, chosen.by_callsign ? chosen.callsign : NULL));

                *selected = (at >= 0) ? at : *selected;
            }
            clamp(selected);
            return true;
        }
        return false;
    }
    if (((ev->type == UI_EVENT_KEY_PRESS) || (ev->type == UI_EVENT_KEY_REPEAT)) && (count > 0)) {
        // As the original: no wrapping
        if (ev->key == UI_KEY_DOWN) {
            *selected = sk2 ? (count - 1) : ((*selected < (count - 1)) ? (*selected + 1) : *selected);
            pick(selected);
            return true;
        }
        if (ev->key == UI_KEY_UP) {
            *selected = (sk2 || (*selected == 0)) ? 0 : (*selected - 1);
            pick(selected);
            return true;
        }
        if ((ev->key == UI_KEY_GREEN) && (ev->type == UI_EVENT_KEY_PRESS)) {
            if (row_get(*selected, &entry) && (entry.timeslot == LAST_HEARD_TS_APRS)) {
                ui_push_titled(&aprs_station_screen, entry.text, ICONS_APRS); // its details
                return false;
            }
            select_for_tx(*selected, sk2);
            return false;
        }
    }
    if ((ev->type == UI_EVENT_KEY_LONG) && (ev->key == UI_KEY_HASH) && !(ev->modifiers & UI_MODIFIER_SK1) && !sk2 &&
        !only_aprs) {
        last_heard_clear(); // its UI_DATA_LAST_HEARD brings the redraw
        chosen.set = false;
        *selected = 0;
        first = 0;
        return true;
    }
    list_handle_back(ev);
    return false;
}

static void draw_row(int row, const last_heard_entry_t *e, bool selected, uint32_t now)
{
    char caller[CALLER_SIZE];
    char sub[SUB_SIZE];
    char elapsed[ELAPSED_SIZE];
    char location[24];
    uint32_t called = e->tg_or_pc & CODEPLUG_CONTACT_ID_MAX;
    int length;

    last_heard_format_caller(e, caller, sizeof(caller));
    if (e->timeslot == LAST_HEARD_TS_APRS) { // its position below, or its text when it sent none
        length = snprintf(sub, sizeof(sub), "APRS  %s", e->has_location ? "" : e->talker_alias);
    } else if (last_heard_is_callsign(e)) {
        length = snprintf(sub, sizeof(sub), "%s  %s", codeplug_mode_name(last_heard_mode(e)), e->called);
    } else if ((e->tg_or_pc >> 24) == LAST_HEARD_PC_FLAG) {
        if (called == own_id) {
            length = snprintf(sub, sizeof(sub), "%s %s", text(TEXT_PRIVATE_CALL), text(TEXT_UI_ME));
        } else {
            length = snprintf(sub, sizeof(sub), "%s %lu", text(TEXT_PRIVATE_CALL), (unsigned long)called);
        }
    } else {
        length = snprintf(sub, sizeof(sub), "%s %lu", text(TEXT_TG), (unsigned long)called);
    }
    if ((e->timeslot <= 1) && (length > 0) && (length < (int)sizeof(sub))) {
        snprintf(&sub[length], sizeof(sub) - length, "  TS%u", (unsigned)(e->timeslot + 1));
    }
    if (e->has_location) {
        size_t used = strlen(sub);

        position_format_short(location, sizeof(location), e->latitude_e5, e->longitude_e5);
        if (used < (sizeof(sub) - 1)) {
            snprintf(&sub[used], sizeof(sub) - used, (sub[used - 1] == ' ') ? "%s" : "  %s", location);
        }
    }
    last_heard_format_elapsed(e, now, elapsed, sizeof(elapsed));

    list_view_row_t data = {
        .icon = (e->timeslot == LAST_HEARD_TS_APRS) ? ICONS_APRS : ICONS_CONTACT,
        .name = caller,
        .value = elapsed,
        .sub = sub,
        .selected = selected,
    };

    list_view_draw_row2(LIST_VIEW_TOP + (row * LIST_VIEW_ROW2_HEIGHT), &data);
}

static void draw(void)
{
    int32_t selected = *ui_state();
    int count = row_count();
    uint32_t now = ui_frame_ms();
    char position[24];

    snprintf(position, sizeof(position), "%d/%d", (int)(selected + 1), count);
    bars_draw_title(text(only_aprs ? TEXT_APRS_STATIONS : TEXT_LAST_HEARD), ((count > 0) ? position : NULL));
    bars_draw_keys(text(TEXT_UI_OK), text(TEXT_UI_BACK));

    if (count == 0) {
        list_view_row_t row = {.icon = ICONS_COUNT, .name = text(TEXT_LIST_EMPTY), .dimmed = true};

        list_view_draw_row(0, &row);
        return;
    }
    for (int row = 0; row < LIST_VIEW_ROWS2; row++) {
        if (!row_get(first + row, &entry)) {
            break;
        }
        draw_row(row, &entry, ((first + row) == selected), now);
    }
}

const ui_screen_t last_heard_screen = {
    .enter = enter,
    .handle = handle,
    .draw = draw,
};
