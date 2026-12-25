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
 * OpenDMR, screen: the number entry of the main firmware (uiTxTgPcContactOwnId.c, DM-32 drawScreen(),
 * docs/manual "号码输入"): what is entered and "# 换类型", the digits large, the contact of the number when the
 * codeplug has it; the contact selection is the menu list. # goes TG, PC, all call, contact, TG ... (#106: not the own
 * ID, which the channel's keys should not change; it has its own entry from the general options)
 *
 * The left key takes it: a TG, PC or the all call overrides the channel's contact (tx_target.c), a contact also sets
 * its timeslot. Then back home. The own ID from the general options is written to the codeplug (kept after power off),
 * then back there. On FM it is the DTMF entry: the digits, * and # type the code, LEFT deletes,
 * the left key sends it (tx_screen_send_dtmf()). On YSF it is the DG-ID entry (0 - 99): the current one shown, the
 * first digit typed replaces it, the left key gives it to the home screen (number_entry_open_dgid()); # in that
 * entry opens the YSF room entry (DTMF # + 5 digits for the hotspot).
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "widgets.h"
#include "draw.h"
#include "fonts.h"
#include "list_screen.h"
#include "codeplug.h"
#include "codeplug_text.h"
#include "contacts.h"
#include "sound.h"
#include "tx_target.h"
#include "dmr.h"
#include "tx_screen.h"
#include "ysf_radio.h"
#include "lock_screen.h"
#include "number_entry.h"
#include "nxdn_id.h"
#include "extra_options.h"

#define DIGITS     CODEPLUG_CONTACT_ID_DIGITS
#define NAME_SIZE  48
// Layout: what is typed plain on the background, its name small above it and an accent underline under it (the field
// being typed), a hint under that, then a line of more
#define FIELD_Y     (HEADER_LINE_Y + 6)
#define FIELD_H     68
#define UNDERLINE_H 2
#define DIGITS_Y    (FIELD_Y + 10) // roboto44's line top: the digits' ink rows 20 - 51 of the field, the cursor under
#define DTMF_Y      (FIELD_Y + 21) // roboto32's: the DTMF code on the digits' baseline
#define CURSOR_H    4              // the DTMF code's cursor, as digit_entry_draw()'s
#define HINT_Y      (FIELD_Y + FIELD_H + 8)
#define LINE_Y     156

enum {
    ENTRY_TG,
    ENTRY_PC,
    ENTRY_ALL,               // the all call: 16777215, no digits typed
    ENTRY_CONTACT,
    ENTRIES,                 // the ones # goes through
    ENTRY_OWN_ID = ENTRIES,  // from the general options only
    ENTRY_DTMF,              // its own, # does not change it
    ENTRY_GATEWAY,           // the APRS-over-DMR gateway, its own too
    ENTRY_DGID,              // YSF: the DG-ID, its own too
    ENTRY_DTMF_ROOM,        // YSF: a DTMF room command, its own too
};

#define DGID_DIGITS       2
#define YSF_ROOM_DIGITS   5 // # + the 5 digits of a YSF/Wires-X room
#define NUMBER_ENTRY_DGID ((void *)6)

static struct {
    int type;
    bool own_only;
    bool nxdn;    // the own NXDN ID (own_only too)
    bool gateway; // the APRS-over-DMR gateway (own_only too)
    bool fresh;   // the DG-ID shown, nothing typed yet: a digit replaces it
    char digits[CODEPLUG_DTMF_CODE_LENGTH + 1]; // DIGITS of a number, or the DTMF code
    int length;
    int contact; // position in all the contacts (codeplug_contact_at())
    bool green_down;
    bool red_down;
} entry;

static codeplug_contact_t contact; // static: not on the UI task stack
static uint8_t dgid_current;
static void (*dgid_set)(uint8_t dgid);

static void set_digits(uint32_t value)
{
    snprintf(entry.digits, sizeof(entry.digits), "%lu", (unsigned long)value);
    entry.length = (int)strlen(entry.digits);
}

static bool read_contact(void)
{
    return codeplug_get_contact(codeplug_contact_at(entry.contact, -1), &contact);
}

static void enter(void *arg)
{
    if (arg == NULL) {
        return; // back from a screen it opened (none)
    }
    memset(&entry, 0, sizeof(entry));
    entry.nxdn = (arg == NUMBER_ENTRY_NXDN_ID);
    entry.gateway = (arg == NUMBER_ENTRY_APRS_GATEWAY);
    entry.own_only = (arg == NUMBER_ENTRY_OWN_ID) || entry.nxdn || entry.gateway;
    entry.type = entry.gateway ? ENTRY_GATEWAY
                              : (entry.own_only ? ENTRY_OWN_ID : ((arg == NUMBER_ENTRY_DTMF) ? ENTRY_DTMF : ENTRY_TG));
    if (arg == NUMBER_ENTRY_DGID) {
        entry.type = ENTRY_DGID;
        entry.own_only = true; // # doesn't change its type: it turns into the YSF room entry
        entry.fresh = true;
        set_digits(dgid_current);
    } else if (arg == NUMBER_ENTRY_YSF_ROOM) {
        entry.type = ENTRY_DTMF_ROOM;
        entry.own_only = true;
        entry.digits[0] = '#'; // the room command's prefix, already there
        entry.digits[1] = '\0';
        entry.length = 1;
    } else if (entry.nxdn) {
        set_digits(nxdn_id_stored());
    } else if (entry.gateway) {
        set_digits(extra_options_aprs_dmr_gateway());
    } else if (entry.own_only) {
        set_digits(codeplug_get_dmr_id());
    }
}

static void next_type(void)
{
    entry.type = (entry.type + 1) % ENTRIES;
    entry.length = 0;
    entry.digits[0] = '\0';
    if (entry.type == ENTRY_CONTACT) {
        entry.contact = 0;
        if (codeplug_contact_count(-1) == 0) {
            entry.type = ENTRY_TG; // none to select
        }
    }
    if (entry.type == ENTRY_ALL) {
        set_digits(CODEPLUG_CONTACT_ID_MAX);
    }
}

void number_entry_open_dgid(uint8_t current, void (*set)(uint8_t dgid))
{
    dgid_current = (current <= CODEPLUG_YSF_DGID_MAX) ? current : 0;
    dgid_set = set;
    ui_push(&number_entry_screen, NUMBER_ENTRY_DGID);
}

static void take(void)
{
    uint32_t value = (uint32_t)strtoul(entry.digits, NULL, 10);

    if (entry.type == ENTRY_DGID) {
        if ((entry.length == 0) || (value > CODEPLUG_YSF_DGID_MAX) || (dgid_set == NULL)) {
            ui_key_beep(SOUND_ERROR);
            return;
        }
        ui_key_beep(SOUND_ACK);
        dgid_set((uint8_t)value);
        ui_pop();
        return;
    }
    if (entry.type == ENTRY_CONTACT) {
        if (!read_contact()) {
            ui_key_beep(SOUND_ERROR);
            return;
        }
        contacts_set_tx(contact.id, (contact.call_type == CODEPLUG_CALL_PRIVATE), codeplug_contact_timeslot(&contact));
        ui_key_beep(SOUND_ACK);
        ui_home();
        return;
    }
    if (entry.nxdn) { // 0: not set
        if (value > NXDN_ID_MAX) {
            ui_key_beep(SOUND_ERROR);
            return;
        }
        ui_key_beep(SOUND_ACK);
        nxdn_id_set((uint16_t)value);
        ui_pop();
        return;
    }
    if (entry.gateway) {
        if ((value == 0) || (value > 0xFFFFFFu)) { // a 24 bit DMR ID
            ui_key_beep(SOUND_ERROR);
            return;
        }
        ui_key_beep(SOUND_ACK);
        extra_options_set_aprs_dmr_gateway(value);
        ui_pop();
        return;
    }
    if ((value < CODEPLUG_CONTACT_ID_MIN) || (value > CODEPLUG_CONTACT_ID_MAX)) {
        ui_key_beep(SOUND_ERROR);
        return;
    }
    ui_key_beep(SOUND_ACK);
    if (entry.type == ENTRY_OWN_ID) {
        codeplug_set_dmr_id(value);
        dmr_set_own_id(value);
        if (entry.own_only) {
            ui_pop();
            return;
        }
    } else {
        contacts_set_tx(value, (entry.type == ENTRY_PC), 0);
    }
    ui_home();
}

static void step(int direction)
{
    if (entry.type == ENTRY_CONTACT) {
        int count = codeplug_contact_count(-1);

        entry.contact = (((entry.contact + direction) % count) + count) % count;
        if (entry.contact == 0) {
            ui_key_beep(SOUND_KEY_FIRST_ITEM);
        }
    } else if (entry.type == ENTRY_DGID) {
        int value = (int)strtoul(entry.digits, NULL, 10) + direction;

        set_digits((uint32_t)((value < 0) ? 0 : ((value > CODEPLUG_YSF_DGID_MAX) ? CODEPLUG_YSF_DGID_MAX : value)));
        entry.fresh = false;
    } else if (entry.length > 0) {
        uint32_t value = (uint32_t)strtoul(entry.digits, NULL, 10);

        if ((direction > 0) ? (value < CODEPLUG_CONTACT_ID_MAX) : (value > 1)) {
            set_digits(value + direction);
        }
    }
}

// The DTMF code: back home, then it is sent from there
static void send_dtmf(void)
{
    uint8_t code[CODEPLUG_DTMF_CODE_LENGTH];

    memset(code, 0xFF, sizeof(code));
    for (int i = 0; i < entry.length; i++) {
        char c = entry.digits[i];

        code[i] = (c == '*') ? 14 : ((c == '#') ? 15 : (uint8_t)(c - '0'));
    }
    ui_pop();
    if (!tx_screen_send_dtmf(code)) {
        sound_play(SOUND_ERROR);
    }
}

// YSF: "#12345" as DTMF data in V/D mode 2 frames: the hotspot's gateway changes its room, our DG-ID stays put.
static void send_ysf_room(void)
{
    uint8_t code[CODEPLUG_DTMF_CODE_LENGTH];

    memset(code, 0xFF, sizeof(code));
    if (entry.length != (1 + YSF_ROOM_DIGITS)) {
        ui_key_beep(SOUND_ERROR);
        return;
    }
    for (int i = 1; i <= YSF_ROOM_DIGITS; i++) {
        char c = entry.digits[i];

        if ((c < '0') || (c > '9')) {
            ui_key_beep(SOUND_ERROR);
            return;
        }
        code[i] = (uint8_t)(c - '0');
    }
    code[0] = 15; // '#'
    code[1 + YSF_ROOM_DIGITS] = 0xFF;
    // No key beep for this key: it would play as the transmission starts, and a beep on the prompt path while the
    // modem sends corrupts what it sends (the header went out wrong, the hotspot took the command as a late entry)
    ui_key_beep(NULL);
    ui_pop();
    if (lock_screen_refuses_tx()) {
        return;
    }
    if (!ysf_radio_send_dtmf(code)) {
        ui_notify_text(TEXT_UI_OK, "YSF busy", UI_NOTICE_ERROR, 1500);
        return;
    }
    ui_notify_text(TEXT_UI_OK, "YSF room sent", UI_NOTICE_OK, 1500);
}

static bool handle_dtmf(const ui_event_t *ev)
{
    int digit = ui_key_digit(ev->key);
    char c = (digit >= 0) ? (char)('0' + digit) : ((ev->key == UI_KEY_STAR) ? '*' : ((ev->key == UI_KEY_HASH) ? '#' : 0));

    if (entry.type == ENTRY_DTMF_ROOM) {
        if ((ev->type == UI_EVENT_KEY_RELEASE) && (ev->key == UI_KEY_GREEN) && entry.green_down) {
            entry.green_down = false;
            send_ysf_room();
            return false;
        }
        if (((ev->type == UI_EVENT_KEY_PRESS) || (ev->type == UI_EVENT_KEY_REPEAT)) && (ev->key == UI_KEY_LEFT) &&
            (entry.length > 1)) {
            entry.digits[--entry.length] = '\0';
            return true;
        }
        if ((ev->type == UI_EVENT_KEY_PRESS) && (digit >= 0) && (entry.length < (1 + YSF_ROOM_DIGITS))) {
            entry.digits[entry.length++] = (char)('0' + digit);
            entry.digits[entry.length] = '\0';
            return true;
        }
        return false;
    }
    if ((ev->type == UI_EVENT_KEY_RELEASE) && (ev->key == UI_KEY_GREEN) && entry.green_down) {
        entry.green_down = false;
        if (entry.length == 0) {
            ui_key_beep(SOUND_ERROR);
            return false;
        }
        send_dtmf();
        return false;
    }
    if (((ev->type == UI_EVENT_KEY_PRESS) || (ev->type == UI_EVENT_KEY_REPEAT)) && (ev->key == UI_KEY_LEFT) &&
        (entry.length > 0)) {
        entry.digits[--entry.length] = '\0';
        return true;
    }
    if ((ev->type == UI_EVENT_KEY_PRESS) && c && (entry.length < CODEPLUG_DTMF_CODE_LENGTH)) {
        entry.digits[entry.length++] = c;
        entry.digits[entry.length] = '\0';
        return true;
    }
    return false;
}

static bool handle(const ui_event_t *ev)
{
    bool press = (ev->type == UI_EVENT_KEY_PRESS);
    bool repeat = press || (ev->type == UI_EVENT_KEY_REPEAT);
    int digit = ui_key_digit(ev->key);

    if (ev->type == UI_EVENT_ROTARY) {
        // as UP / DOWN: the all call and a DTMF code are not numbers to step
        if ((entry.type != ENTRY_ALL) && (entry.type != ENTRY_DTMF) && (entry.type != ENTRY_DTMF_ROOM)) {
            step(ev->steps);
        }
        return true;
    }
    if (press) {
        entry.green_down |= (ev->key == UI_KEY_GREEN);
        entry.red_down |= (ev->key == UI_KEY_RED);
    }
    if ((ev->type == UI_EVENT_KEY_RELEASE) && (ev->key == UI_KEY_RED) && entry.red_down) {
        ui_pop();
        return false;
    }
    if ((entry.type == ENTRY_DTMF) || (entry.type == ENTRY_DTMF_ROOM)) {
        return handle_dtmf(ev);
    }
    if ((ev->type == UI_EVENT_KEY_RELEASE) && (ev->key == UI_KEY_GREEN) && entry.green_down) {
        entry.green_down = false;
        take();
        return true;
    }
    if (press && (ev->key == UI_KEY_HASH)) {
        if (entry.type == ENTRY_DGID) {
            enter(NUMBER_ENTRY_YSF_ROOM); // this entry becomes the room's (one entry state: not a screen over it)
            return true;
        }
        if (!entry.own_only) {
            next_type();
            return true;
        }
    }
    if (repeat && ((ev->key == UI_KEY_UP) || (ev->key == UI_KEY_DOWN)) && (entry.type != ENTRY_ALL)) {
        // the contacts as the menu lists (down: the next one), the numbers up: + 1
        step(((ev->key == UI_KEY_UP) != (entry.type == ENTRY_CONTACT)) ? 1 : -1);
        return true;
    }
    if ((entry.type == ENTRY_CONTACT) || (entry.type == ENTRY_ALL)) {
        return false; // nothing typed
    }
    if (repeat && (ev->key == UI_KEY_LEFT) && (entry.length > 0)) {
        entry.digits[--entry.length] = '\0';
        entry.fresh = false;
        return true;
    }
    if ((entry.type == ENTRY_DGID) && press && (digit >= 0)) {
        if (entry.fresh || ((entry.length == 1) && (entry.digits[0] == '0'))) {
            entry.length = 0; // the one shown, or a lone 0: replaced
        }
        entry.fresh = false;
        if (entry.length < DGID_DIGITS) {
            entry.digits[entry.length++] = (char)('0' + digit);
            entry.digits[entry.length] = '\0';
        }
        return true;
    }
    if (press && (digit >= 0) && (entry.length < DIGITS) && ((entry.length > 0) || (digit > 0))) {
        entry.digits[entry.length++] = (char)('0' + digit);
        entry.digits[entry.length] = '\0';
        return true;
    }
    return false;
}

static void draw_contacts(void)
{
    int count = codeplug_contact_count(-1);
    char position[24];

    snprintf(position, sizeof(position), "%d/%d", entry.contact + 1, count);
    bars_draw_title(text(TEXT_UI_SELECT_CONTACT), position);
    int32_t rows = list_view_rows_shown();

    for (int row = 0; row < rows; row++) {
        int at = list_row_index_n(row, entry.contact, count, rows);
        char name[NAME_SIZE];
        char value[24];

        if (at < 0) {
            break;
        }
        if (!codeplug_get_contact(codeplug_contact_at(at, -1), &contact)) {
            continue;
        }
        codeplug_text_name(contact.name, CODEPLUG_NAME_LENGTH, name, sizeof(name));

        list_view_row_t data = {.name = name, .value = value, .selected = (at == entry.contact)};

        if (contact.call_type == CODEPLUG_CALL_PRIVATE) {
            data.icon = ICONS_CONTACT;
            snprintf(value, sizeof(value), "%s", text(TEXT_PC));
        } else {
            data.icon = ICONS_TALKGROUP;
            snprintf(value, sizeof(value), "%s %lu", text(TEXT_TG), (unsigned long)contact.id);
        }
        list_view_draw_row_shown(row, &data);
    }
    bars_draw_keys(text(TEXT_UI_OK), text(TEXT_UI_BACK));
}

// The field of what is typed: its name small above the value on the left; corner: a note on the right (what # does),
// NULL: none; the accent underline under the value between the safe margins
static void draw_field(const char *label, const char *corner)
{
    draw_text(WIDGET_SAFE, FIELD_Y + 3, label, &font_roboto12_bold, FONT_ALIGN_LEFT, THEME_COLOUR_ACCENT);
    if (corner != NULL) {
        draw_text(FB_WIDTH - WIDGET_SAFE, FIELD_Y + 3, corner, &font_roboto12, FONT_ALIGN_RIGHT, THEME_COLOUR_TEXT_DIM);
    }
    draw_fill_rect(WIDGET_SAFE, FIELD_Y + FIELD_H - UNDERLINE_H, FB_WIDTH - (2 * WIDGET_SAFE), UNDERLINE_H,
                   THEME_COLOUR_ACCENT);
}

// The line under the hint: a separator, then a text
static void draw_note(const char *note)
{
    separator_draw(WIDGET_SAFE, LINE_Y, FB_WIDTH - (2 * WIDGET_SAFE));
    draw_text(WIDGET_SAFE, LINE_Y + 10, note, &font_roboto17, FONT_ALIGN_LEFT, THEME_COLOUR_TEXT_SECOND);
}

// The status bar stays on top: the entry is opened from the home screen, as the main firmware's
static void draw(void)
{
    static const text_id_t labels[ENTRY_OWN_ID + 1] = {TEXT_TG_ENTRY, TEXT_PC_ENTRY, TEXT_ALL_CALL, TEXT_CONTACT,
                                                       TEXT_USER_DMR_ID};
    bars_status_t status = {0};
    digit_entry_t shown = {.max = DIGITS};
    char buffer[NAME_SIZE + 16];

    if (entry.type == ENTRY_CONTACT) {
        draw_contacts();
        return;
    }
    bars_draw_status(&status);
    if ((entry.type == ENTRY_DTMF) || (entry.type == ENTRY_DTMF_ROOM)) {
        int32_t end;
        int limit = (entry.type == ENTRY_DTMF_ROOM) ? (1 + YSF_ROOM_DIGITS) : CODEPLUG_DTMF_CODE_LENGTH;

        draw_field(text(TEXT_DTMF_ENTRY), NULL);
        end = font_draw_text(WIDGET_SAFE, DTMF_Y, entry.digits, &font_roboto32_bold, FONT_ALIGN_LEFT,
                             theme_colour(THEME_COLOUR_TEXT));
        if (entry.length < limit) { // the cursor where the next one goes, under the line as the digits' entries
            draw_fill_rect(end, DTMF_Y + font_roboto32_bold.line_height - 2, 16, CURSOR_H, THEME_COLOUR_ACCENT);
        }
        if (entry.type == ENTRY_DTMF_ROOM) {
            draw_text(WIDGET_SAFE, HINT_Y, "YSF: # + 5 digits -> hotspot room", &font_roboto17, FONT_ALIGN_LEFT,
                      THEME_COLOUR_TEXT_LABEL);
        }
        bars_draw_keys(text(TEXT_UI_OK), text(TEXT_UI_BACK));
        return;
    }
    if (entry.type == ENTRY_DGID) {
        shown.max = DGID_DIGITS;
        draw_field("DG-ID", NULL);
        memcpy(shown.digits, entry.digits, DGID_DIGITS);
        shown.count = (uint8_t)entry.length;
        digit_entry_draw(&shown, WIDGET_SAFE, DIGITS_Y);
        snprintf(buffer, sizeof(buffer), "%s: %u   (0 - %u)", text(TEXT_UI_NOW), (unsigned)dgid_current,
                 (unsigned)CODEPLUG_YSF_DGID_MAX);
        draw_text(WIDGET_SAFE, HINT_Y, buffer, &font_roboto17, FONT_ALIGN_LEFT, THEME_COLOUR_TEXT_LABEL);
        draw_note(text(TEXT_UI_UP_DOWN_STEP));
        bars_draw_keys(text(TEXT_UI_OK), text(TEXT_UI_BACK));
        return;
    }
    text_id_t label = entry.nxdn ? TEXT_NXDN_ID
                                 : ((entry.type == ENTRY_GATEWAY) ? TEXT_APRS_GATEWAY : labels[entry.type]);

    draw_field(text(label), (entry.own_only ? NULL : text(TEXT_UI_HASH_TYPE)));
    memcpy(shown.digits, entry.digits, DIGITS);
    shown.count = (uint8_t)entry.length;
    digit_entry_draw(&shown, WIDGET_SAFE, DIGITS_Y);

    if ((entry.type == ENTRY_OWN_ID) || (entry.type == ENTRY_GATEWAY)) {
        snprintf(buffer, sizeof(buffer), "%s: %lu", text(TEXT_UI_NOW),
                 (unsigned long)(entry.gateway ? extra_options_aprs_dmr_gateway()
                                               : (entry.nxdn ? nxdn_id_get() : codeplug_get_dmr_id())));
        draw_text(WIDGET_SAFE, HINT_Y, buffer, &font_roboto17, FONT_ALIGN_LEFT, THEME_COLOUR_TEXT_LABEL);
        draw_note(text(TEXT_UI_OK_SAVE_ID));
    } else if (entry.type != ENTRY_ALL) {
        draw_text(WIDGET_SAFE, HINT_Y, text(TEXT_UI_UP_DOWN_STEP), &font_roboto17, FONT_ALIGN_LEFT,
                  THEME_COLOUR_TEXT_LABEL);

        // The number's contact when the codeplug has it: a chip of the number, the name after it
        bool pc = (entry.type == ENTRY_PC);
        uint32_t id = (uint32_t)strtoul(entry.digits, NULL, 10);
        int index = (entry.length > 0) ? codeplug_contact_find(id, (pc ? CODEPLUG_CALL_PRIVATE : CODEPLUG_CALL_GROUP), 0)
                                       : 0;

        if ((index != 0) && codeplug_get_contact(index, &contact)) {
            char name[NAME_SIZE];
            int32_t x;

            separator_draw(WIDGET_SAFE, LINE_Y, FB_WIDTH - (2 * WIDGET_SAFE));
            snprintf(buffer, sizeof(buffer), "%s %lu", text(pc ? TEXT_PC : TEXT_TG), (unsigned long)id);
            x = chip_draw_icon(WIDGET_SAFE, LINE_Y + 10, (pc ? ICONS_CONTACT : ICONS_TALKGROUP), buffer,
                               &font_roboto17, THEME_COLOUR_ACCENT, true);
            codeplug_text_name(contact.name, CODEPLUG_NAME_LENGTH, name, sizeof(name));
            draw_text_fitted(x, LINE_Y + 10 + ((WIDGET_CHIP_HEIGHT - font_roboto17.line_height) / 2), name,
                             &font_roboto17, FB_WIDTH - WIDGET_SAFE - x, THEME_COLOUR_TEXT_LABEL);
        }
    }
    bars_draw_keys(text(TEXT_UI_OK), text(TEXT_UI_BACK));
}

const ui_screen_t number_entry_screen = {
    .enter = enter,
    .handle = handle,
    .draw = draw,
};
