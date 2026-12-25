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
 * OpenDMR, the DMR caller panel (uiUtilities.c renderQSODataDM32(), DM-32 drawing; docs/manual dmr-rx): receiving and
 * the ID, the callsign; the name, the city and state (an option), the country (the database of tools/ids/id_db.py;
 * the country from the ID's first digits when it is not in it), the position when the call carries an ETSI GPS Info LC
 * (the distance and direction from ours, or its coordinates when ours is not known: position.c), as many as are known,
 * as large as they fit; the talk group over the S meter.
 */

#include <stdio.h>
#include <string.h>
#include "widgets.h"
#include "draw.h"
#include "fonts.h"
#include "icons.h"
#include "text.h"
#include "radio.h"
#include "frame_values.h"
#include "codeplug.h"
#include "codeplug_text.h"
#include "last_heard.h"
#include "dmr_ids.h"
#include "position.h"
#include "extra_options.h"
#include "systime.h"
#include "ui.h"
#include "vfo_screen.h"
#include "mdc1200.h"
#include "qso_panel.h"

// Fixed lines, whatever is known (the position comes a second or two into a call: nothing moves when it does). The
// card style (widgets.h): the caller on a plain card (no colour edge), the chips under it (the talk group, the
// call's time, the NAC or RAN); the frequencies at the card's foot; the caller's position beside the country
#define CARD_Y       60
#define CARD_H       154 // the callsign, the three lines (name, place, country), the frequencies at its foot
#define CARD_H_SHORT 96  // a mode with callsigns only (M17, YSF, D-STAR): the callsign, the frequencies
#define IN_X         (WIDGET_SAFE + 10) // as the channel screen's name card
#define CALLSIGN_Y   (CARD_Y - 2) // roboto44_bold's line top: its capitals' ink from row 8 of the card
#define CHIPS_GAP    8            // under the card
#define FOOT_LINE    32  // the frequencies' hairline from the card's bottom
#define FOOT_TEXT    26  // their text line's top from the card's bottom
#define S_METER_Y    250 // the compact one, as on the channel and VFO screens
#define ALL_CALL     0xFFFFFF

enum {
    DETAIL_NAME = 0,
    DETAIL_PLACE,
    DETAIL_COUNTRY,
    DETAILS
};

static const int32_t DETAIL_Y[DETAILS] = {CARD_Y + 46, CARD_Y + 73, CARD_Y + 95};

static const font_t *const DETAIL_FONTS[DETAILS] = {&font_roboto24_bold, &font_roboto20, &font_roboto20};

// The channel's frequencies at the foot of the caller's card, under a hairline: the receive one in the text colour,
// the transmit one in its colour, as the dual watch shows them (Saira 17; "--": receive only; "RX" / "TX" labels: no
// room for both); none on a channel with the frequencies hidden
static void draw_frequencies(int32_t card_bottom)
{
    static codeplug_channel_t channel; // not on the UI task's stack
    const freq_style_t *style = &FREQ_STYLE_DUAL_WATCH;
    const int32_t top = card_bottom - FOOT_TEXT;
    const int32_t baseline = top + font_roboto17.ascent;
    char shown[16];

    if (!fb_window_rows(card_bottom - FOOT_LINE - 2, card_bottom) || !radio_get_channel(&channel) ||
        (!vfo_screen_is_home() && extra_option(EXTRA_OPTION_HIDE_FREQUENCY))) {
        return;
    }
    separator_draw(IN_X, card_bottom - FOOT_LINE, FB_WIDTH - WIDGET_SAFE - 10 - IN_X);
    for (int tx = 0; tx < 2; tx++) {
        uint32_t frequency = tx ? channel.tx_freq : channel.rx_freq;

        if (tx && codeplug_channel_rx_only(&channel)) {
            snprintf(shown, sizeof(shown), "--");
        } else {
            snprintf(shown, sizeof(shown), "%lu.%05lu", (unsigned long)(frequency / 100000),
                     (unsigned long)(frequency % 100000));
        }
        (void)freq_text_draw(tx ? (FB_WIDTH / 2) + 6 : IN_X, baseline - style->large->ascent, shown, style,
                             tx ? THEME_COLOUR_TX : THEME_COLOUR_TEXT);
    }
}

static const theme_colour_t DETAIL_COLOURS[DETAILS] = {THEME_COLOUR_TEXT, THEME_COLOUR_TEXT_LABEL,
                                                       THEME_COLOUR_TEXT_LABEL};

// The chips under the caller's card, left to right while they fit (a long talk group name first)
typedef struct {
    int32_t x;
    int32_t y;
} chips_t;

static void chip_add(chips_t *chips, icons_id_t icon, const char *chip_text, theme_colour_t colour, bool strong)
{
    const font_t *font = &font_roboto17;

    if (chip_text && chip_text[0] && ((chips->x + chip_width(icon, chip_text, font)) <= (FB_WIDTH - WIDGET_SAFE))) {
        chips->x = chip_draw_icon(chips->x, chips->y, icon, chip_text, font, colour, strong);
    }
}

static void chip_add_time(chips_t *chips)
{
    uint32_t s = frame_call_seconds();
    char buffer[12];

    snprintf(buffer, sizeof(buffer), "%lu:%02lu", (unsigned long)(s / 60), (unsigned long)(s % 60));
    chip_add(chips, ICONS_COUNT, buffer, THEME_COLOUR_TEXT_DIM, false);
}

static uint32_t info_id = 0; // the caller of info, its dmr_ids_key() (the database is read once a caller)
static bool info_found = false;
static dmr_ids_info_t info;
static char country[64];

// The caller's text of the last heard list ("callsign name ..." of the contacts or the DMR IDs, else the talker
// alias; the alias first with the TA priorities of the settings), "" when not known; key: dmr_ids_key() (an NXDN
// caller's entry is not another mode's with the same number)
static void caller_text(uint32_t key, char *out, size_t size)
{
    last_heard_entry_t entry;

    out[0] = '\0';
    // Search all last heard entries for this ID (not just position 0) because the
    // talker alias arrives in a separate LC block and may not be at position 0 yet
    for (int i = 0; i < last_heard_count(); i++) {
        if (last_heard_get(i, &entry) && !last_heard_is_callsign(&entry) &&
            (dmr_ids_key(last_heard_mode(&entry), entry.id) == key)) {
            bool alias = (entry.talker_alias[0] != 0) && (dmr_ids_talker_alias_first() || (entry.text[0] == 0));

            snprintf(out, size, "%s", alias ? entry.talker_alias : entry.text);
            return;
        }
    }
}

// "callsign rest": the callsign alone, then the rest (uiUtilitySplitCallsign())
// The large line: 44 px bold (ASCII only, tools/fonts/regen_fonts.py), 32 px bold when the callsign doesn't fit or has
// a letter beyond ASCII (a talker alias with a name: 32 px has Latin-1 and Latin Extended-A, and a font file's glyphs)
static const font_t *callsign_font(const char *callsign, int32_t width)
{
    if (!font_has_text(&font_roboto44_bold, callsign) || (font_text_width(&font_roboto44_bold, callsign) > width)) {
        return &font_roboto32_bold;
    }
    return &font_roboto44_bold;
}

static void split_callsign(const char *text, char *callsign, size_t callsign_size, char *rest, size_t rest_size)
{
    const char *space = strchr(text, ' ');
    int length = (int)(space ? (size_t)(space - text) : strlen(text));

    snprintf(callsign, callsign_size, "%.*s", length, text);
    rest[0] = '\0';
    if (space) {
        while (*space == ' ') {
            space++;
        }
        snprintf(rest, rest_size, "%s", space);
    }
}

// The caller's place from the database (ours: tools/ids/id_db.py), the country from a DMR ID's first digits when it is
// not in it (digits; not for P25: a system's unit ID says nothing of a country, #610) and there is no database or the
// ID is in it without a place (an ID of no database's: none, #647); key: dmr_ids_key()
static void look_up(uint32_t key, bool digits)
{
    static bool info_digits;

    if ((key != info_id) || (digits != info_digits)) {
        info_id = key;
        info_digits = digits;
        info_found = dmr_ids_info(key, &info);
        country[0] = '\0';
        if (info_found && info.country[0]) {
            snprintf(country, sizeof(country), "%s", info.country);
        } else if (digits && ((dmr_ids_count() == 0) || dmr_ids_lookup(key, country, sizeof(country)))) {
            // a database there without this ID: not registered, its first digits say nothing (#647)
            if (!dmr_ids_country(key, country, sizeof(country))) {
                country[0] = '\0'; // the lookup's text in it
            }
        }
    }
}

// A talk group's name: its group call contact's, else ""
static void group_name(uint32_t tg, char *out, size_t size)
{
    codeplug_contact_t contact;
    int index = codeplug_contact_find(tg, CODEPLUG_CALL_GROUP, 0);

    out[0] = '\0';
    if ((index > 0) && codeplug_get_contact(index, &contact)) {
        codeplug_text_name(contact.name, CODEPLUG_NAME_LENGTH, out, size);
    }
}

// lookup: the caller looked up in the DMR IDs (its name, place, country: dmr_ids_lookup_for()), else its ID alone
static void draw(const dmr_call_t *call, const char *mode, const char *status_item, const char *bottom_right,
                 const char *channel_name, const char *power, const char *tg_right, bool lookup)
{
    bool private_call = ((call->tg_or_pc >> 24) == LAST_HEARD_PC_FLAG);
    uint32_t called = call->tg_or_pc & 0xFFFFFF;
    const font_t *call_font; // callsign_font()
    bars_status_t status = {.state = BARS_RECEIVING};
    s_meter_data_t meter = {.active = true, .open = true, .compact = true};
    codeplug_channel_t on;
    bool nxdn = mode && (strcmp(mode, "NXDN") == 0);
    bool nxdn48 = nxdn && !(radio_get_channel(&on) && codeplug_channel_nxdn96(&on));
    uint32_t key = dmr_ids_key(nxdn ? CODEPLUG_MODE_NXDN : CODEPLUG_MODE_DMR, call->source); // the database's (#401)
    bars_mode_t bottom = {.mode = mode,
                          .item1 = power, // as the screen's (NXDN48: 6.25 kHz; NXDN96 12.5)
                          .item2 = nxdn48 ? "6.25K" : "12.5K"};
    char caller[LAST_HEARD_TEXT_SIZE];
    char callsign[LAST_HEARD_TEXT_SIZE];
    char rest[LAST_HEARD_TEXT_SIZE];
    char id[20];
    char location[32];
    char place[96];
    char line[40];
    char tg_name[LAST_HEARD_TEXT_SIZE] = "";
    const char *details[DETAILS];

    s_meter_set_signal(&meter, frame_signal_dbm());
    status.item1 = status_item;
    status.item1_bold = true;
    if (bottom_right) { // DMR: the timeslot and colour code where the channel and VFO screens have them
        bottom.item2 = NULL;
        bottom.right = bottom_right;
    }
    bars_draw_status(&status);

    caller[0] = '\0';
    if (lookup) {
        caller_text(key, caller, sizeof(caller));
    } else {
        (void)dmr_ids_contact_name(call->source, caller, sizeof(caller)); // P25 lookup off: a private contact only
    }
    // no identity: source 0 or the all-call address (only P25 draws such a call: an LDU1 without a source, #324;
    // the DMR and NXDN screens draw none with source 0)
    if ((call->source == 0) || (call->source == ALL_CALL)) {
        snprintf(callsign, sizeof(callsign), "%s", text(TEXT_UNKNOWN));
        rest[0] = '\0';
        id[0] = '\0';
    } else if (caller[0] == '\0') {
        snprintf(callsign, sizeof(callsign), "%lu", (unsigned long)call->source);
        rest[0] = '\0';
        id[0] = '\0'; // the number is already the large line
    } else {
        split_callsign(caller, callsign, sizeof(callsign), rest, sizeof(rest));
        snprintf(id, sizeof(id), "%lu", (unsigned long)call->source);
    }

    if (private_call) {
        if (called == codeplug_get_dmr_id()) {
            snprintf(line, sizeof(line), "%s %lu", text(TEXT_UI_ME), (unsigned long)called);
        } else {
            snprintf(line, sizeof(line), "%s %lu", text(TEXT_UI_PC_TO), (unsigned long)called);
        }
    } else {
        if (called == ALL_CALL) {
            snprintf(line, sizeof(line), "%s", text(TEXT_ALL_CALL));
        } else {
            snprintf(line, sizeof(line), "%s %lu", text(TEXT_TG), (unsigned long)called);
            group_name(called, tg_name, sizeof(tg_name));
            if (strcmp(tg_name, line) == 0) {
                tg_name[0] = '\0'; // named as its number: once (as the channel screen)
            }
        }
    }

    // The channel (or VFO) on the left, the caller's ID on the right: the page's header line (card.c)
    header_line_draw(HEADER_LINE_Y, channel_name, id);

    // The caller's card: the callsign large, the lines known under it
    const int32_t in_width = FB_WIDTH - WIDGET_SAFE - 8 - IN_X;

    card_draw(CARD_Y, CARD_Y + CARD_H, CARD_RADIUS, false, 0);
    draw_frequencies(CARD_Y + CARD_H);
    call_font = callsign_font(callsign, in_width);
    draw_text(IN_X, CALLSIGN_Y + (font_roboto44_bold.ascent - call_font->ascent), callsign, call_font, FONT_ALIGN_LEFT,
              THEME_COLOUR_TEXT);

    if (lookup) {
        look_up(key, !(mode && (strcmp(mode, "P25") == 0)));
    }
    details[DETAIL_NAME] = rest;
    place[0] = '\0';
    if (lookup && info_found && !extra_option(EXTRA_OPTION_HIDE_CALLER_PLACE) && (info.city[0] || info.state[0])) {
        snprintf(place, sizeof(place), "%.47s%s%.45s", info.city, ((info.city[0] && info.state[0]) ? ", " : ""),
                 info.state);
    }
    details[DETAIL_PLACE] = place;
    details[DETAIL_COUNTRY] = lookup ? country : ""; // the database's, or from a DMR ID's digits

    // The caller's position (ETSI GPS Info LC), when the call carries it: on the country's line, on the right (its
    // icon, the distance and direction, or the coordinates), the country before it
    int32_t country_width = in_width;

    if (call->has_location && fb_window_rows(DETAIL_Y[DETAIL_COUNTRY] - 4, DETAIL_Y[DETAIL_COUNTRY] + 28)) {
        const font_t *font = DETAIL_FONTS[DETAIL_COUNTRY];
        int32_t right = IN_X + in_width;

        position_format(location, sizeof(location), call->latitude_e5, call->longitude_e5);
        if (font_text_width(font, location) > ((in_width * 2) / 3)) {
            position_format_short(location, sizeof(location), call->latitude_e5, call->longitude_e5);
        }
        right -= font_text_width(font, location);
        draw_text(right, DETAIL_Y[DETAIL_COUNTRY], location, font, FONT_ALIGN_LEFT, THEME_COLOUR_TEXT_SECOND);
        right -= ICONS_WIDTH + 4;
        icons_draw(right, DETAIL_Y[DETAIL_COUNTRY] + ((font->line_height - ICONS_SIZE) / 2), ICONS_LOCATION,
                   THEME_COLOUR_RX);
        country_width = right - 10 - IN_X;
    }
    for (int i = 0; i < DETAILS; i++) {
        if (details[i][0] && ((i != DETAIL_COUNTRY) || (country_width > 0))) {
            draw_text_fitted(IN_X, DETAIL_Y[i], details[i], DETAIL_FONTS[i],
                             (i == DETAIL_COUNTRY) ? country_width : in_width, DETAIL_COLOURS[i]);
        }
    }

    // The chips: the talk group (its name, the number after it), the call's time, the NAC / RAN (tg_right)
    chips_t chips = {.x = WIDGET_SAFE, .y = CARD_Y + CARD_H + CHIPS_GAP};

    chip_add(&chips, (private_call ? ICONS_CONTACT : ICONS_TALKGROUP), (tg_name[0] ? tg_name : line), THEME_COLOUR_RX,
             true);
    if (tg_name[0]) {
        chip_add(&chips, ICONS_COUNT, line, THEME_COLOUR_TEXT_DIM, false);
    }
    chip_add_time(&chips);
    chip_add(&chips, ICONS_COUNT, tg_right, THEME_COLOUR_TEXT_DIM, false);
    s_meter_draw(S_METER_Y, &meter);
    bars_draw_mode(&bottom);
}

void qso_panel_draw(const dmr_call_t *call, const char *channel_name, const char *power)
{
    char ts_cc[16];

    snprintf(ts_cc, sizeof(ts_cc), "TS%d  CC%u", call->timeslot + 1, (unsigned)call->cc);
    draw(call, "DMR", NULL, ts_cc, channel_name, power, NULL, true);
}

void qso_panel_draw_p25(const p25_call_t *call, const char *channel_name, const char *power)
{
    dmr_call_t shown = {.source = call->src, .tg_or_pc = p25_call_tg_or_pc(call)};
    char nac_text[12];
    char voice[12]; // trunk following: the voice channel's frequency, MHz (5 decimals only when needed)

    snprintf(nac_text, sizeof(nac_text), "NAC %03X", call->nac);
    if (call->voice_freq % 10) {
        snprintf(voice, sizeof(voice), "%lu.%05lu", (unsigned long)(call->voice_freq / 100000),
                 (unsigned long)(call->voice_freq % 100000));
    } else {
        snprintf(voice, sizeof(voice), "%lu.%04lu", (unsigned long)(call->voice_freq / 100000),
                 (unsigned long)((call->voice_freq % 100000) / 10));
    }
    draw(&shown, "P25", call->voice_freq ? voice : NULL, NULL, channel_name, power, nac_text,
         dmr_ids_lookup_for(CODEPLUG_MODE_P25));
}

// a call of a mode with callsigns (M17, YSF, D-STAR; MDC1200 on FM): src ("" not known yet: the mode's name shown
// dimmed), to, status_item on the status bar (or NULL), to_right right of the destination (or NULL), position on the
// header's right (or NULL: the caller's position when the call carries one), the bandwidth in the bottom bar
static void draw_callsign_call(const char *mode, const char *src, const char *to, const char *status_item,
                               const char *to_right, const char *country, const char *position,
                               const char *channel_name, const char *power, const char *bandwidth)
{
    const font_t *call_font; // callsign_font()
    bars_status_t status = {.state = BARS_RECEIVING};
    s_meter_data_t meter = {.active = true, .open = true, .compact = true};
    bars_mode_t bottom = {.mode = mode, .item1 = power, .item2 = bandwidth};
    const char *callsign = src[0] ? src : mode;

    s_meter_set_signal(&meter, frame_signal_dbm());
    status.item1 = status_item;
    status.item1_bold = true;
    bars_draw_status(&status);

    header_line_draw(HEADER_LINE_Y, channel_name, NULL);
    card_draw(CARD_Y, CARD_Y + CARD_H_SHORT, CARD_RADIUS, false, 0);
    draw_frequencies(CARD_Y + CARD_H_SHORT);
    call_font = callsign_font(callsign, FB_WIDTH - WIDGET_SAFE - 8 - IN_X);
    draw_text(IN_X, CALLSIGN_Y + (font_roboto44_bold.ascent - call_font->ascent), callsign, call_font, FONT_ALIGN_LEFT,
              src[0] ? THEME_COLOUR_TEXT : THEME_COLOUR_TEXT_LABEL);

    // Under the callsign: its country (from the callsign, #571) on the left, the caller's position on the right
    // as on the DMR card's country line; the position alone centred (not a new line in the header)
    if (country && country[0]) {
        const int32_t in_width = FB_WIDTH - WIDGET_SAFE - 8 - IN_X;
        int32_t country_width = in_width;

        if (position && position[0]) {
            int32_t right = IN_X + in_width - font_text_width(&font_roboto20, position);

            draw_text(right, CARD_Y + 44, position, &font_roboto20, FONT_ALIGN_LEFT, THEME_COLOUR_TEXT_SECOND);
            right -= ICONS_WIDTH + 4;
            icons_draw(right, CARD_Y + 44 + ((font_roboto20.line_height - ICONS_SIZE) / 2), ICONS_LOCATION,
                       THEME_COLOUR_RX);
            country_width = right - 10 - IN_X;
        }
        if (country_width > 0) {
            draw_text_fitted(IN_X, CARD_Y + 44, country, &font_roboto20, country_width,
                             DETAIL_COLOURS[DETAIL_COUNTRY]);
        }
    } else if (position && position[0]) {
        draw_text(FB_WIDTH / 2, CARD_Y + 44, position, &font_roboto20, FONT_ALIGN_CENTER, THEME_COLOUR_TEXT_SECOND);
    }

    // The chips: to whom, the call's time, the DG-ID or the repeater (to_right)
    chips_t chips = {.x = WIDGET_SAFE, .y = CARD_Y + CARD_H_SHORT + CHIPS_GAP};
    chip_add(&chips, ICONS_TALKGROUP, to, THEME_COLOUR_RX, true);
    chip_add_time(&chips);
    chip_add(&chips, ICONS_COUNT, to_right, THEME_COLOUR_TEXT_DIM, false);
    s_meter_draw(S_METER_Y, &meter);
    bars_draw_mode(&bottom);
}

void qso_panel_draw_m17(const m17_call_t *call, const char *channel_name, const char *power)
{
    const char *to = (strcmp(call->dst, "ALL") == 0) ? text(TEXT_ALL_CALL) : call->dst;

    draw_callsign_call("M17", call->src, to, call->muted ? "DATA" : NULL, NULL, dmr_country_of_callsign(call->src),
                       NULL, channel_name, power, "12.5K");
}

void qso_panel_draw_ysf(const ysf_call_t *call, const char *channel_name, const char *power)
{
    // ten '*' (or not known yet): a group / CQ call
    const char *to = (!call->dst[0] || (call->dst[0] == '*')) ? text(TEXT_ALL_CALL) : call->dst;
    char dgid[12];
    char location[24];
    const char *position = NULL;

    if (call->has_location) {
        position_format_short(location, sizeof(location), call->latitude_e5, call->longitude_e5);
        position = location;
    }
    snprintf(dgid, sizeof(dgid), "DG-ID %u", (unsigned)call->dgid);
    draw_callsign_call("YSF", call->src, to, call->muted ? "DATA" : (call->vw ? "VW" : NULL), dgid,
                       dmr_country_of_callsign(call->src), position, channel_name, power, "12.5K");
}

void qso_panel_draw_dstar(const dstar_call_t *call, const char *channel_name, const char *power)
{
    char src[16];
    const char *to = (!call->ur[0] || !strcmp(call->ur, "CQCQCQ")) ? text(TEXT_ALL_CALL) : call->ur;
    const char *rpt = (call->rpt1[0] && strcmp(call->rpt1, "DIRECT")) ? call->rpt1 : NULL;

    if (call->my2[0]) {
        snprintf(src, sizeof(src), "%s/%s", call->my1, call->my2);
    } else {
        snprintf(src, sizeof(src), "%s", call->my1);
    }
    draw_callsign_call("D-STAR", src, to, NULL, rpt, dmr_country_of_callsign(call->my1), NULL,
                       call->msg[0] ? call->msg : channel_name, power, "12.5K");
}

void qso_panel_draw_mdc(const mdc_rx_call_t *call, bool wide, const char *channel_name, const char *power)
{
    static uint32_t frame = 0;
    static char caller[LAST_HEARD_TEXT_SIZE]; // looked up once a frame (a contact from the SPI flash), not per strip
    char id[8];
    char line[24];

    if ((frame != ui_frame()) || !caller[0]) {
        frame = ui_frame();
        mdc_rx_caller_text(call->unit_id, caller, sizeof(caller));
    }
    snprintf(id, sizeof(id), "%04X", call->unit_id);
    if (strcmp(caller, id) != 0) {
        snprintf(line, sizeof(line), "MDC1200  %s", id);
    } else {
        snprintf(line, sizeof(line), "MDC1200");
    }
    draw_callsign_call("FM", caller, NULL, (call->op == MDC1200_OP_EMERGENCY) ? "EMERG" : NULL, NULL, line, NULL,
                       channel_name, power, wide ? "25K" : "12.5K");
}

// The latest symbols: the first ones dropped till the rest fit the smaller callsign font
void qso_panel_draw_dtmf(const char *symbols, bool wide, const char *channel_name, const char *power)
{
    while ((symbols[0] != '\0') && (font_text_width(&font_roboto32_bold, symbols) > (FB_WIDTH - WIDGET_SAFE - 8 - IN_X))) {
        symbols++;
    }
    draw_callsign_call("FM", symbols, NULL, NULL, NULL, "DTMF", NULL, channel_name, power, wide ? "25K" : "12.5K");
}

void qso_panel_draw_tetra(const tetra_result_t *cell, const char *channel_name)
{
    const tetra_cell *c = &cell->cell;
    const tetra_call_t *call = &cell->call;
    char network[16];
    char cc[12];
    char la[16];
    char place[40];

    snprintf(network, sizeof(network), "%u-%u", (unsigned)c->mcc, (unsigned)c->mnc);
    snprintf(cc, sizeof(cc), "CC %u", (unsigned)c->colour_code);
    snprintf(la, sizeof(la), "LA %u", (unsigned)c->location_area);
    // the country of the MCC: a DMR ID's first three digits are its country's MCC
    if (!dmr_ids_country((uint32_t)c->mcc * 10000u, place, sizeof(place))) {
        snprintf(place, sizeof(place), "MCC %u", (unsigned)c->mcc);
    }
    if (call->active) {
        // a call: who talks (its SSI, "" not known), to whom (a group's GSSI or an individual's ISSI), its timeslot;
        // ENC: encrypted, never played; MUTE: the voice off (tetra_radio_set_voice())
        char talker[12] = "";
        char to[16] = "";
        char ts[8] = "";
        const char *status = call->encrypted || cell->aie ? "ENC" : (cell->playing ? NULL : "MUTE");

        if (call->talker) {
            snprintf(talker, sizeof(talker), "%lu", (unsigned long)call->talker);
        }
        if (call->called) {
            snprintf(to, sizeof(to), "%lu", (unsigned long)call->called);
        }
        for (int tn = 0; tn < 4; tn++) {
            if (call->tn_mask & (1u << tn)) {
                snprintf(ts, sizeof(ts), "TS %d", tn + 1);
                break;
            }
        }
        draw_callsign_call("TETRA", talker, to[0] ? to : NULL, status, ts[0] ? ts : cc, place, network,
                           channel_name, text(TEXT_RX_ONLY), "25K");
        return;
    }
    draw_callsign_call("TETRA", network, c->sysinfo_valid ? la : NULL, NULL, cc, place, NULL, channel_name,
                       text(TEXT_RX_ONLY), "25K"); // receive only, as the VFO's bottom bar says
}

void qso_panel_draw_nxdn(const nxdn_call_t *call, const char *channel_name, const char *power)
{
    dmr_call_t shown = {.source = call->src, .tg_or_pc = nxdn_call_tg_or_pc(call)};
    char ran_text[12];

    snprintf(ran_text, sizeof(ran_text), "RAN %u", (unsigned)call->ran);
    draw(&shown, "NXDN", NULL, NULL, channel_name, power, ran_text, dmr_ids_lookup_for(CODEPLUG_MODE_NXDN));
}

// A DMR-ID caller (DMR, P25, NXDN): the callsign (the ID when not known) and the rest ("ID name ..."); key:
// dmr_ids_key()
static void id_summary(uint32_t key, qso_summary_t *out)
{
    uint32_t id = key & ~DMR_IDS_NXDN;
    char caller[LAST_HEARD_TEXT_SIZE];
    char rest[LAST_HEARD_TEXT_SIZE];

    caller_text(key, caller, sizeof(caller));
    if (caller[0]) {
        split_callsign(caller, out->title, sizeof(out->title), rest, sizeof(rest));
        snprintf(out->text, sizeof(out->text), "%lu %s", (unsigned long)id, rest);
    } else {
        snprintf(out->title, sizeof(out->title), "%lu", (unsigned long)id);
    }
}

// "TG 46001" or "PC 4600123" (last_heard.h: a private call's flag in the top byte)
static int talk_group(uint32_t tg_or_pc, char *out, size_t size)
{
    bool private_call = ((tg_or_pc >> 24) == LAST_HEARD_PC_FLAG);

    return snprintf(out, size, "%s %lu", private_call ? "PC" : "TG", (unsigned long)(tg_or_pc & 0xFFFFFF));
}

bool qso_panel_summary(uint8_t mode, qso_summary_t *out)
{
    dmr_call_t dmr;
    p25_call_t p25;
    nxdn_call_t nxdn;
    m17_call_t m17;
    ysf_call_t ysf;
    dstar_call_t dstar;
    int n;

    memset(out, 0, sizeof(*out));
    if ((mode == CODEPLUG_MODE_DMR) && frame_dmr_call(&dmr)) {
        id_summary(dmr.source, out);
        n = talk_group(dmr.tg_or_pc, out->line, sizeof(out->line));
        snprintf(out->line + n, sizeof(out->line) - (size_t)n, "   TS%u   CC%u", dmr.timeslot + 1U, (unsigned)dmr.cc);
        return true;
    }
    if ((mode == CODEPLUG_MODE_P25) && frame_p25_call(&p25) && p25.src_known) {
        id_summary(p25.src, out);
        n = talk_group(p25_call_tg_or_pc(&p25), out->line, sizeof(out->line));
        snprintf(out->line + n, sizeof(out->line) - (size_t)n, "   NAC %03X", p25.nac);
        return true;
    }
    if ((mode == CODEPLUG_MODE_NXDN) && frame_nxdn_call(&nxdn) && (nxdn.src != 0)) {
        id_summary(dmr_ids_key(CODEPLUG_MODE_NXDN, nxdn.src), out);
        n = talk_group(nxdn_call_tg_or_pc(&nxdn), out->line, sizeof(out->line));
        snprintf(out->line + n, sizeof(out->line) - (size_t)n, "   RAN %u", nxdn.ran);
        return true;
    }
    if ((mode == CODEPLUG_MODE_M17) && frame_m17_call(&m17) && m17.src[0]) {
        snprintf(out->title, sizeof(out->title), "%s", m17.src);
        snprintf(out->line, sizeof(out->line), "> %s", m17.dst[0] ? m17.dst : "ALL");
        return true;
    }
    if ((mode == CODEPLUG_MODE_YSF) && frame_ysf_call(&ysf) && ysf.src[0]) {
        snprintf(out->title, sizeof(out->title), "%s", ysf.src);
        snprintf(out->line, sizeof(out->line), "> %s   DG-ID %u", ysf.dst, ysf.dgid);
        return true;
    }
    if ((mode == CODEPLUG_MODE_DSTAR) && frame_dstar_call(&dstar) && dstar.header) {
        snprintf(out->title, sizeof(out->title), "%s", dstar.my1);
        snprintf(out->text, sizeof(out->text), "%s", dstar.my2);
        snprintf(out->line, sizeof(out->line), "UR %s   %s", dstar.ur, dstar.rpt1);
        return true;
    }
    return false;
}
