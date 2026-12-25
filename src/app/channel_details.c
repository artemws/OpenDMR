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
 * OpenDMR, screen: the channel details (menuChannelDetails.c, docs/ui-design.md 5.6). The 27 items of the
 * channel (or VFO) of the home screen, in a list as the settings: UP / DOWN move, LEFT / RIGHT (and the rotary) change
 * the value of the channel itself (the home screen's, channel_screen_edit() / vfo_screen_vfo()): the radio follows after
 * the event (ui_tune()). A change is in use at once and kept (no OK / Cancel): the channel is written to the codeplug
 * (a VFO saved) once, when the screen is left (the right key, held: home) or at the power off.
 * Rx, Tx and DMR ID: the keypad enters a number (8 digits, then the left key or the 8th digit sets it, LEFT deletes,
 * the right key cancels); P25's NAC the same in 3 hex digits, 2 and 3 tapped again giving A - C and D - F (#474).
 * LEFT / RIGHT on Rx / Tx set Tx to Rx plus a repeater shift. The name is edited in place with text_entry.c (keypad
 * letters, LEFT / RIGHT move, SK2 + LEFT deletes, SK2 + RIGHT inserts).
 *
 * The main firmware changes a copy, applied by the left key, written to the codeplug only with SK2 held (else the
 * change lasts until the channel is left); here the change is in use at once and always written.
 */

#include <stdio.h>
#include <string.h>
#include "widgets.h"
#include "draw.h"
#include "fonts.h"
#include "text.h"
#include "list_screen.h"
#include "settings.h"
#include "codeplug.h"
#include "dstar_radio.h"
#include "codeplug_text.h"
#include "vfo_screen.h"
#include "channel_screen.h"
#include "tx_target.h"
#include "tones.h"
#include "text_entry.h"
#include "power.h"
#include "channel_details.h"
#include "channel_actions.h"
#include "lockouts.h"

enum {
    ITEM_NAME = 0,
    ITEM_RX,
    ITEM_TX,
    ITEM_MODE,
    ITEM_DMR_ID,
    ITEM_COLOUR_CODE,
    ITEM_TIMESLOT,
    ITEM_TG_LIST,
    ITEM_CONTACT,
    ITEM_RX_CSS,
    ITEM_TX_CSS,
    ITEM_BANDWIDTH,
    ITEM_STEP,
    ITEM_TOT,
    ITEM_RX_ONLY,
    ITEM_P25_TRUNK,
    ITEM_RATE,
    ITEM_ZONE_SKIP,
    ITEM_ALL_SKIP,
    ITEM_VOX,
    ITEM_POWER,
    ITEM_SQUELCH,
    ITEM_BEEP,
    ITEM_ECO,
    ITEM_TA_TX_TS1,
    ITEM_TA_TX_TS2,
    ITEM_APRS,
    ITEM_FORCE_DMO,
    ITEM_COUNT
};

// Bits of the channel (codeplug.h of the main firmware)
#define FLAG1_OPTIONAL_DMR_ID CODEPLUG_FLAG1_OPTIONAL_DMR_ID // libre_dmr_flag1
#define FLAG1_NO_BEEP         0x40
#define FLAG1_NO_ECO          0x20
#define FLAG1_FORCE_DMO       0x04
#define FLAG2_TIMESLOT_2      0x40
#define FLAG4_VOX             0x40
#define FLAG4_ZONE_SKIP       0x20
#define FLAG4_ALL_SKIP        0x10
#define FLAG4_RX_ONLY         0x04
#define FLAG4_BANDWIDTH_25K   0x02
#define TA_TX_TS1_SHIFT       0 // flag1: talker alias Tx, 2 bits a timeslot: off, APRS, text, both
#define TA_TX_TS2_SHIFT       2
#define TA_TX_MASK            0x03
#define TA_TX_BOTH            3
#define DMR_ID_DEFAULT        0x00001600 // rx_signaling, arts_interval, encrypt when there is no channel DMR ID
#define DMR_ID_MAX            16777215
#define COLOUR_CODE_MAX       15
#define SQUELCH_MAX           21 // 0: from the settings, 1 - 21: 0 - 100 % in 5 % steps
#define POWER_MAX             10 // 0: from the settings, 1 - 10: the levels (10: user power)
#define TOT_MAX               255
#define TOT_UNIT_S            15
#define VFO_STEP_SHIFT        4
#define CSS_FAST_STEP         5 // held LEFT / RIGHT

#define NAME_LENGTH    CODEPLUG_NAME_LENGTH
#define DIGITS         8
#define FREQ_DOT_AFTER 3
#define NAC_DIGITS     3 // P25's NAC in hex
#define VALUE_SIZE     32

// Repeater shifts of LEFT / RIGHT on Rx / Tx, in 100 kHz
static const uint8_t shifts[] = {0, 6, 10, 15, 16, 20, 46, 50, 70, 76, 90, 94};
#define SHIFT_MAX ((int)(sizeof(shifts) / sizeof(shifts[0])) - 1)

static codeplug_channel_t *edit;    // the home screen's channel or VFO, changed in place
static codeplug_channel_t original; // as it was when the screen was entered: written when it changed
static int ref;                 // channel_details_current_ref() when it was opened
static char name[NAME_LENGTH + 1];
static bool active; // on screen (the power off writes it)
static bool name_editable; // not for a VFO
static text_entry_t name_entry;
static int shift_index;
static digit_entry_t entry; // Rx, Tx, DMR ID
static int entry_item;
static bool entry_open;          // the grid's: an entry the menu key started, no digit typed yet
static bool entry_keeps_offset; // the grid's: a receive frequency typed moves the transmit one along

int channel_details_current_ref(void)
{
    if (vfo_screen_is_home()) {
        return -1 - vfo_screen_current();
    }
    return channel_screen_channel;
}

static bool is_vfo(void)
{
    return ref < 0;
}

static bool is_dmr(void)
{
    return edit->mode == CODEPLUG_MODE_DMR;
}

static bool is_p25(void)
{
    return edit->mode == CODEPLUG_MODE_P25;
}

static bool is_nxdn(void)
{
    return edit->mode == CODEPLUG_MODE_NXDN;
}

static bool is_m17(void)
{
    return edit->mode == CODEPLUG_MODE_M17;
}

static bool is_ysf(void)
{
    return edit->mode == CODEPLUG_MODE_YSF;
}

static bool is_dstar(void)
{
    return edit->mode == CODEPLUG_MODE_DSTAR;
}

// P25's NAC (codeplug.h): LEFT / RIGHT 1, held 0x10 (0x000 - 0xFFF; 0xF7E receives any)
static void step_nac(int direction, bool fast)
{
    int next = (int)codeplug_p25_nac(edit) + direction * (fast ? 0x10 : 1);

    if (next < 0) {
        next = 0;
    } else if (next > CODEPLUG_P25_NAC_MAX) {
        next = CODEPLUG_P25_NAC_MAX;
    }
    codeplug_set_p25_nac(edit, (uint16_t)next);
}

static int *selected(void)
{
    return (int *)ui_state();
}

// The label: "Tone" the receive one, "Tone(TX)" the transmit one (CTCSS or DCS shows in the value: 88.5Hz, D023N)
static void format_css(bool tx, uint16_t tone, char *label, size_t label_size, char *out, size_t size)
{
    snprintf(label, label_size, "%s%s", text(TEXT_UI_TONE), tx ? "(TX)" : "");
    if (edit->mode != CODEPLUG_MODE_FM) { // a channel with an APRS configuration too (#400): its voice uses them
        snprintf(out, size, "%s", text(TEXT_N_A));
    } else if (tone == CODEPLUG_CSS_NONE) {
        snprintf(out, size, "%s", text(TEXT_NONE));
    } else {
        tones_format(tone, out, size);
    }
}

/* The DMR ID of the channel (codeplugChannelGetOptionalDMRID()) */

static uint32_t dmr_id(void)
{
    return codeplug_channel_dmr_id(edit);
}

static void set_dmr_id(uint32_t id)
{
    bool valid = ((id >= 1) && (id <= DMR_ID_MAX));
    uint32_t stored = (valid ? id : DMR_ID_DEFAULT);

    edit->libre_dmr_flag1 =
        (uint8_t)((edit->libre_dmr_flag1 & ~FLAG1_OPTIONAL_DMR_ID) | (valid ? FLAG1_OPTIONAL_DMR_ID : 0));
    edit->rx_signaling = (uint8_t)(stored >> 16);
    edit->arts_interval = (uint8_t)(stored >> 8);
    edit->encrypt = (uint8_t)stored;
}

/* Values */

static void find_shift(void);

// Tx = Rx + the next repeater shift (applyShiftOffset()), from the offset Tx has now (a frequency typed changes it)
static void apply_shift(int direction)
{
    find_shift();
    int next = shift_index + direction;

    if ((next < -SHIFT_MAX) || (next > SHIFT_MAX)) {
        return;
    }

    int32_t shift = (int32_t)shifts[(next < 0) ? -next : next] * ((next < 0) ? -10000 : 10000); // 100 kHz in 10 Hz
    uint32_t tx = edit->rx_freq + (uint32_t)shift;

    if (codeplug_frequency_is_valid(tx)) {
        shift_index = next;
        edit->tx_freq = tx;
    }
}

static void set_bit(uint8_t *byte, uint8_t mask, bool on)
{
    *byte = (uint8_t)(on ? (*byte | mask) : (*byte & ~mask));
}

static void step_value(uint8_t *value, int direction, int min, int max)
{
    int next = *value + direction;

    if ((next >= min) && (next <= max)) {
        *value = (uint8_t)next;
    }
}

// The TG list, contact and APRS configuration items step through the ones in the codeplug, "none" (0) first

static void step_rx_group(int direction)
{
    codeplug_rx_group_t group;
    int number = edit->rx_group_list;

    do {
        number += direction;
    } while ((number > 0) && (number <= CODEPLUG_RX_GROUPS_MAX) && !codeplug_get_rx_group(number, &group));
    if ((number >= 0) && (number <= CODEPLUG_RX_GROUPS_MAX)) {
        edit->rx_group_list = (uint8_t)number;
    }
}

static void step_contact(int direction)
{
    int count = codeplug_contact_count(-1);
    int position = -1; // "none"

    for (int i = 0; i < count; i++) {
        if (codeplug_contact_at(i, -1) == edit->contact) {
            position = i;
            break;
        }
    }
    position += direction;
    if ((position >= -1) && (position < count)) {
        edit->contact = (uint16_t)((position < 0) ? 0 : codeplug_contact_at(position, -1));
    }
}

static void step_aprs(int direction)
{
    codeplug_aprs_config_t config;
    int index = edit->aprs_config_index;

    do {
        index += direction;
    } while ((index > 0) && (index <= CODEPLUG_APRS_CONFIGS_MAX) && !codeplug_get_aprs_config(index, &config));
    if ((index >= 0) && (index <= CODEPLUG_APRS_CONFIGS_MAX)) {
        edit->aprs_config_index = (uint8_t)index;
    }
}

// LEFT (-1) / RIGHT (+1) on an item, as menuChannelDetails.c handleEvent()
static void change(int item, int direction, bool fast, uint8_t modifiers)
{
    bool on = (direction > 0);
    bool fm = !is_dmr();

    switch (item) {
        case ITEM_RX:
        case ITEM_TX:
            apply_shift(direction);
            break;
        case ITEM_MODE: { // FM, AM, USB, LSB, DMR (DMR is 12.5 kHz)
            uint8_t old_mode = edit->mode;

            edit->mode = codeplug_mode_step(edit->mode, direction);
            vfo_screen_step_mode_changed(edit, old_mode);
            if ((edit->mode == CODEPLUG_MODE_DMR) || (edit->mode == CODEPLUG_MODE_NXDN) ||
                (edit->mode == CODEPLUG_MODE_M17) || (edit->mode == CODEPLUG_MODE_YSF) ||
                (edit->mode == CODEPLUG_MODE_DSTAR)) {
                set_bit(&edit->flag4, FLAG4_BANDWIDTH_25K, false);
            }
            if (edit->mode == CODEPLUG_MODE_NXDN) {
                codeplug_set_nxdn_ran(edit, codeplug_nxdn_ran(edit)); // a P25 NAC's byte: a RAN again
            }
            if (edit->mode == CODEPLUG_MODE_M17) {
                codeplug_set_m17_can(edit, codeplug_m17_can(edit)); // another mode's byte: a CAN
            }
            break;
        }
        case ITEM_COLOUR_CODE:
            if (is_p25()) {
                step_nac(direction, fast);
            } else if (is_nxdn()) {
                uint8_t ran = codeplug_nxdn_ran(edit);
                step_value(&ran, direction * (fast ? 8 : 1), 0, CODEPLUG_NXDN_RAN_MAX);
                codeplug_set_nxdn_ran(edit, ran);
            } else if (is_m17()) {
                uint8_t can = codeplug_m17_can(edit);
                step_value(&can, direction, 0, CODEPLUG_M17_CAN_MAX);
                codeplug_set_m17_can(edit, can);
            } else if (is_ysf()) {
                uint8_t dgid = codeplug_ysf_dgid(edit);
                step_value(&dgid, direction * (fast ? 10 : 1), 0, CODEPLUG_YSF_DGID_MAX);
                codeplug_set_ysf_dgid(edit, dgid);
            } else if (is_dstar()) { // simplex, or via the D-STAR settings' repeater
                codeplug_set_dstar_via_repeater(edit, !codeplug_dstar_via_repeater(edit));
            } else if (!fm) {
                uint8_t cc = codeplug_colour_code(edit); // from the colour code in use (the byte may hold a NAC)
                step_value(&cc, direction, 0, COLOUR_CODE_MAX);
                edit->tx_colour = cc;
            }
            break;
        case ITEM_TIMESLOT:
            if (!fm) {
                set_bit(&edit->flag2, FLAG2_TIMESLOT_2, on);
            }
            break;
        case ITEM_RX_CSS:
        case ITEM_TX_CSS:
            if (fm && !is_nxdn() && !is_m17() && !is_ysf() && !is_dstar()) {
                {
                    uint16_t *tone = ((item == ITEM_RX_CSS) ? &edit->rx_tone : &edit->tx_tone);

                    *tone = tones_step(*tone, direction * (fast ? CSS_FAST_STEP : 1));
                }
            }
            break;
        case ITEM_BANDWIDTH:
            if (fm && !is_nxdn() && !is_m17() && !is_ysf() && !is_dstar()) {
                set_bit(&edit->flag4, FLAG4_BANDWIDTH_25K, on);
            }
            break;
        case ITEM_STEP: {
            int count = (int)vfo_screen_step_count(edit);
            int step = (edit->vfo_flag5 >> VFO_STEP_SHIFT) + direction;

            step = (step < 0) ? 0 : ((step >= count) ? (count - 1) : step);
            edit->vfo_flag5 = (uint8_t)((edit->vfo_flag5 & 0x0F) | (step << VFO_STEP_SHIFT));
            break;
        }
        case ITEM_TOT:
            step_value(&edit->tot, direction, 0, TOT_MAX);
            break;
        case ITEM_RX_ONLY:
            set_bit(&edit->flag4, FLAG4_RX_ONLY, on);
            break;
        case ITEM_P25_TRUNK: // a P25 control channel (codeplug_channel_p25_trunk())
            if (is_p25()) {
                set_bit(&edit->flag3, CODEPLUG_FLAG3_P25_TRUNK, on);
            }
            break;
        case ITEM_RATE: // NXDN48 / NXDN96 (codeplug_channel_nxdn96()); YSF: DN / VW (codeplug_channel_ysf_vw())
            if (is_nxdn()) {
                set_bit(&edit->flag3, CODEPLUG_FLAG3_NXDN96, on);
            } else if (is_ysf()) {
                set_bit(&edit->flag3, CODEPLUG_FLAG3_YSF_VW, on);
            }
            break;
        case ITEM_ZONE_SKIP:
            set_bit(&edit->flag4, FLAG4_ZONE_SKIP, on);
            break;
        case ITEM_ALL_SKIP:
            set_bit(&edit->flag4, FLAG4_ALL_SKIP, on);
            break;
        case ITEM_VOX:
            set_bit(&edit->flag4, FLAG4_VOX, on);
            break;
        case ITEM_POWER:
            // a VFO has its own power always (vfo_screen_vfo()): no "from the master"
            step_value(&edit->libre_dmr_power, direction, is_vfo() ? 1 : 0, POWER_MAX);
            break;
        case ITEM_SQUELCH:
            if (fm) {
                step_value(&edit->sql, direction, 0, SQUELCH_MAX);
            }
            break;
        case ITEM_BEEP: // the bits are "no beep", "no eco"
            set_bit(&edit->libre_dmr_flag1, FLAG1_NO_BEEP, !on);
            break;
        case ITEM_ECO:
            set_bit(&edit->libre_dmr_flag1, FLAG1_NO_ECO, !on);
            break;
        case ITEM_TA_TX_TS1:
        case ITEM_TA_TX_TS2:
            if (!fm) {
                int shift = ((item == ITEM_TA_TX_TS1) ? TA_TX_TS1_SHIFT : TA_TX_TS2_SHIFT);
                uint8_t value = (uint8_t)((edit->flag1 >> shift) & TA_TX_MASK);

                step_value(&value, direction, 0, TA_TX_BOTH);
                edit->flag1 = (uint8_t)((edit->flag1 & ~(TA_TX_MASK << shift)) | (value << shift));
            }
            break;
        case ITEM_FORCE_DMO:
            if (!fm) {
                set_bit(&edit->libre_dmr_flag1, FLAG1_FORCE_DMO, on);
            }
            break;
        case ITEM_TG_LIST:
            if (!fm || is_p25() || is_nxdn()) {
                step_rx_group(direction);
            }
            break;
        case ITEM_CONTACT:
            if (!fm || is_p25() || is_nxdn()) {
                step_contact(direction);
            }
            break;
        case ITEM_APRS: // every mode: a DMR channel sends its position over DMR with it (aprs.c, #269)
            step_aprs(direction);
            break;
        default:
            break;
    }
}

static const char *on_off(bool on)
{
    return text(on ? TEXT_ON : TEXT_OFF);
}

// A bool of the channel: a switch (list_view.c)
static bool item_is_bool(int item)
{
    return (item == ITEM_RX_ONLY) || (item == ITEM_P25_TRUNK) || (item == ITEM_ZONE_SKIP) || (item == ITEM_ALL_SKIP) ||
           (item == ITEM_VOX) || (item == ITEM_BEEP) || (item == ITEM_ECO) || (item == ITEM_FORCE_DMO);
}

static void format_frequency(uint32_t frequency, char *out, size_t size)
{
    digit_entry_format_frequency(frequency, out, size);
    snprintf(out + strlen(out), size - strlen(out), "MHz");
}

// The label and the value of an item (menuChannelDetails.c updateScreen())
// While the grid's items are found: N/A as a mark no text is (in Chinese N/A and None read the same)
#define NA_MARK "\x01"
static bool finding_na;

static void format_item(int item, char *label, size_t label_size, char *out, size_t size)
{
    static const text_id_t ta_values[] = {TEXT_OFF, TEXT_APRS, TEXT_TA_TEXT, TEXT_BOTH};
    static const text_id_t labels[ITEM_COUNT] = {
        [ITEM_NAME] = TEXT_NAME,
        [ITEM_MODE] = TEXT_MODE,
        [ITEM_DMR_ID] = TEXT_DMR_ID,
        [ITEM_COLOUR_CODE] = TEXT_COLOUR_CODE,
        [ITEM_TIMESLOT] = TEXT_TIMESLOT,
        [ITEM_TG_LIST] = TEXT_TG_LIST,
        [ITEM_CONTACT] = TEXT_CONTACT,
        [ITEM_BANDWIDTH] = TEXT_BANDWIDTH,
        [ITEM_STEP] = TEXT_STEPFREQ,
        [ITEM_TOT] = TEXT_TOT,
        [ITEM_RX_ONLY] = TEXT_RX_ONLY,
        [ITEM_P25_TRUNK] = TEXT_P25_TRUNK_FOLLOW,
        [ITEM_RATE] = TEXT_NXDN_RATE,
        [ITEM_ZONE_SKIP] = TEXT_ZONE_SKIP,
        [ITEM_ALL_SKIP] = TEXT_ALL_SKIP,
        [ITEM_POWER] = TEXT_CHANNEL_POWER,
        [ITEM_SQUELCH] = TEXT_SQUELCH,
        [ITEM_BEEP] = TEXT_BEEP,
        [ITEM_ECO] = TEXT_ECO,
        [ITEM_TA_TX_TS1] = TEXT_TRANSMITTALKERALIASTS1,
        [ITEM_TA_TX_TS2] = TEXT_TRANSMITTALKERALIASTS2,
        [ITEM_APRS] = TEXT_APRS,
        [ITEM_FORCE_DMO] = TEXT_DMR_FORCE_DMO,
    };
    bool fm = !is_dmr();
    const char *na = finding_na ? NA_MARK : text(TEXT_N_A);

    snprintf(label, label_size, "%s", text(labels[item]));
    out[0] = '\0';

    switch (item) {
        case ITEM_NAME:
            codeplug_text_name(name, NAME_LENGTH, out, size);
            if (is_vfo() && (out[0] == '\0')) {
                snprintf(out, size, "VFO %c", ((ref == -1) ? 'A' : 'B'));
            }
            break;
        case ITEM_RX:
            snprintf(label, label_size, "%s", text(TEXT_RX));
            format_frequency(edit->rx_freq, out, size);
            break;
        case ITEM_TX:
            snprintf(label, label_size, "%s", text(TEXT_TX));
            format_frequency(edit->tx_freq, out, size);
            break;
        case ITEM_MODE:
            snprintf(out, size, "%s", codeplug_mode_name(edit->mode));
            break;
        case ITEM_DMR_ID:
            if (fm) {
                snprintf(out, size, "%s", na);
            } else if (dmr_id() == 0) {
                snprintf(out, size, "%s", text(TEXT_NONE));
            } else {
                snprintf(out, size, "%lu", (unsigned long)dmr_id());
            }
            break;
        case ITEM_COLOUR_CODE:
            if (is_p25()) {
                uint16_t nac = codeplug_p25_nac(edit);

                snprintf(label, label_size, "NAC");
                if ((nac == CODEPLUG_P25_NAC_RX_ANY) || (nac == 0xF7F)) {
                    snprintf(out, size, "%03X (%s)", nac, text(TEXT_ALL));
                } else {
                    snprintf(out, size, "%03X", nac);
                }
            } else if (is_nxdn()) {
                uint8_t ran = codeplug_nxdn_ran(edit);

                snprintf(label, label_size, "RAN");
                if (ran == 0) { // receives any RAN (transmits 0)
                    snprintf(out, size, "0 (%s)", text(TEXT_ALL));
                } else {
                    snprintf(out, size, "%u", ran);
                }
            } else if (is_m17()) {
                snprintf(label, label_size, "CAN");
                snprintf(out, size, "%u", codeplug_m17_can(edit));
            } else if (is_ysf()) {
                snprintf(label, label_size, "DG-ID");
                snprintf(out, size, "%u", codeplug_ysf_dgid(edit)); // transmitted; any received
            } else if (is_dstar()) {
                snprintf(label, label_size, "RPT");
                if (codeplug_dstar_via_repeater(edit)) {
                    dstar_radio_repeater(out, size); // "VA3BPF B" (the D-STAR settings), or "-" if none set
                } else {
                    snprintf(out, size, "DIRECT");
                }
            } else if (fm) {
                snprintf(out, size, "%s", na);
            } else {
                snprintf(out, size, "%u", codeplug_colour_code(edit));
            }
            break;
        case ITEM_TIMESLOT:
            if (fm) {
                snprintf(out, size, "%s", na);
            } else {
                snprintf(out, size, "%u", ((edit->flag2 & FLAG2_TIMESLOT_2) ? 2 : 1));
            }
            break;
        case ITEM_TG_LIST:
        case ITEM_CONTACT: {
            unsigned number = ((item == ITEM_TG_LIST) ? edit->rx_group_list : edit->contact);

            if (fm && !is_p25() && !is_nxdn()) {
                snprintf(out, size, "%s", na);
            } else if (number == 0) {
                snprintf(out, size, "%s", text(TEXT_NONE));
            } else if (item == ITEM_TG_LIST) {
                codeplug_rx_group_t group;

                if (codeplug_get_rx_group((int)number, &group)) {
                    codeplug_text_name(group.name, CODEPLUG_NAME_LENGTH, out, size);
                } else {
                    snprintf(out, size, "%u", number);
                }
            } else {
                codeplug_contact_t contact;

                if (codeplug_get_contact((int)number, &contact)) {
                    codeplug_text_name(contact.name, CODEPLUG_NAME_LENGTH, out, size);
                } else {
                    snprintf(out, size, "%u", number);
                }
            }
            break;
        }
        case ITEM_RX_CSS:
            format_css(false, edit->rx_tone, label, label_size, out, size);
            if (is_nxdn() || is_m17() || is_ysf() || is_dstar()) {
                snprintf(out, size, "%s", na);
            }
            break;
        case ITEM_TX_CSS:
            format_css(true, edit->tx_tone, label, label_size, out, size);
            if (is_nxdn() || is_m17() || is_ysf() || is_dstar()) {
                snprintf(out, size, "%s", na);
            }
            break;
        case ITEM_BANDWIDTH:
            if (is_nxdn()) { // as the rate: NXDN48, NXDN96 (Rate)
                snprintf(out, size, "%s", codeplug_channel_nxdn96(edit) ? "12.5kHz" : "6.25kHz");
                break;
            }
            snprintf(out, size, "%s", ((!fm || is_m17() || is_ysf() || is_dstar())
                                           ? ((is_m17() || is_ysf() || is_dstar()) ? "12.5kHz" : na)
                                                       : ((edit->flag4 & FLAG4_BANDWIDTH_25K) ? "25kHz" : "12.5kHz")));
            break;
        case ITEM_STEP: {
            unsigned step = vfo_screen_step_of(edit); // 10 Hz: 25kHz, 12.5kHz, 6.25kHz (no zeros after the point)

            if ((step % 100) == 0) {
                snprintf(out, size, "%ukHz", step / 100);
            } else if ((step % 10) == 0) {
                snprintf(out, size, "%u.%ukHz", step / 100, (step % 100) / 10);
            } else {
                snprintf(out, size, "%u.%02ukHz", step / 100, step % 100);
            }
            break;
        }
        case ITEM_TOT:
            if (edit->tot == 0) {
                snprintf(out, size, "%s", text(TEXT_OFF));
            } else {
                snprintf(out, size, "%us", (unsigned)(edit->tot * TOT_UNIT_S));
            }
            break;
        case ITEM_RX_ONLY:
            snprintf(out, size, "%s", on_off(edit->flag4 & FLAG4_RX_ONLY));
            break;
        case ITEM_P25_TRUNK:
            snprintf(out, size, "%s", is_p25() ? on_off(codeplug_channel_p25_trunk(edit)) : na);
            break;
        case ITEM_RATE:
            snprintf(out, size, "%s",
                     is_nxdn() ? (codeplug_channel_nxdn96(edit) ? "NXDN96" : "NXDN48")
                               : (is_ysf() ? (codeplug_channel_ysf_vw(edit) ? "VW" : "DN") : na));
            break;
        case ITEM_ZONE_SKIP:
            snprintf(out, size, "%s", on_off(edit->flag4 & FLAG4_ZONE_SKIP));
            break;
        case ITEM_ALL_SKIP:
            snprintf(out, size, "%s", on_off(edit->flag4 & FLAG4_ALL_SKIP));
            break;
        case ITEM_VOX:
            snprintf(label, label_size, "%s", text(TEXT_VOX));
            snprintf(
                out, size, "%s",
                ((fm && (edit->aprs_config_index != 0)) ? na : text((edit->flag4 & FLAG4_VOX) ? TEXT_ON : TEXT_OFF)));
            break;
        case ITEM_POWER:
            if (edit->libre_dmr_power == 0) {
                snprintf(out, size, "%s", text(TEXT_FROM_MASTER));
            } else {
                snprintf(out, size, "%s", bars_power_label((edit->libre_dmr_power - 1) % POWER_MAX));
            }
            break;
        case ITEM_SQUELCH:
            if (!fm) {
                snprintf(out, size, "%s", na);
            } else if (edit->sql == 0) {
                snprintf(out, size, "%s", text(TEXT_FROM_MASTER));
            } else {
                snprintf(out, size, "%u%%", 5U * (edit->sql - 1U));
            }
            break;
        case ITEM_BEEP:
            snprintf(out, size, "%s", on_off(!(edit->libre_dmr_flag1 & FLAG1_NO_BEEP)));
            break;
        case ITEM_ECO:
            snprintf(out, size, "%s", on_off(!(edit->libre_dmr_flag1 & FLAG1_NO_ECO)));
            break;
        case ITEM_TA_TX_TS1:
        case ITEM_TA_TX_TS2: {
            int shift = ((item == ITEM_TA_TX_TS1) ? TA_TX_TS1_SHIFT : TA_TX_TS2_SHIFT);

            snprintf(out, size, "%s", (fm ? na : text(ta_values[(edit->flag1 >> shift) & TA_TX_MASK])));
            break;
        }
        case ITEM_APRS:
            if (edit->aprs_config_index == 0) {
                snprintf(out, size, "%s", text(TEXT_NONE));
            } else {
                codeplug_aprs_config_t config;

                if (codeplug_get_aprs_config(edit->aprs_config_index, &config)) {
                    codeplug_text_name(config.name, sizeof(config.name), out, size);
                } else {
                    snprintf(out, size, "%u", edit->aprs_config_index);
                }
            }
            break;
        case ITEM_FORCE_DMO:
            snprintf(out, size, "%s", (fm ? na : on_off(edit->libre_dmr_flag1 & FLAG1_FORCE_DMO)));
            break;
        default:
            break;
    }
}

/* Number entry: Rx, Tx (xxx.xxxxx MHz), DMR ID */

static bool is_number_item(int item)
{
    return (item == ITEM_RX) || (item == ITEM_TX) || ((item == ITEM_DMR_ID) && is_dmr()) ||
           ((item == ITEM_COLOUR_CODE) && is_p25()); // the NAC: 3 hex digits (#474)
}

// The number entered: true when it was set
static bool entry_set(uint32_t value)
{
    if (entry_item == ITEM_DMR_ID) {
        if (value > DMR_ID_MAX) {
            return false;
        }
        set_dmr_id(value);
    } else if (entry_item == ITEM_COLOUR_CODE) {
        codeplug_set_p25_nac(edit, (uint16_t)value); // 3 hex digits: 0x000 - 0xFFF, all of them NACs
    } else if (!codeplug_frequency_is_valid(value)) {
        return false;
    } else if (entry_item == ITEM_RX) {
        uint32_t tx = value + (edit->tx_freq - edit->rx_freq);

        if (entry_keeps_offset && codeplug_frequency_is_valid(tx)) {
            edit->tx_freq = tx;
        }
        edit->rx_freq = value;
    } else {
        edit->tx_freq = value;
    }
    return true;
}

// Keys while a number is entered (all of them); true: handled
static bool handle_entry(const ui_event_t *ev)
{
    if (!digit_entry_active(&entry)) {
        return false;
    }
    digit_entry_handle(&entry, ev, entry_set);
    return true;
}

/* The screen */

static void power_off_save(void);

// The repeater shift Tx has now, when it is one of them, else none (the next LEFT / RIGHT from there)
static void find_shift(void)
{
    int32_t offset = (int32_t)(edit->tx_freq - edit->rx_freq);

    shift_index = 0;
    for (int i = -SHIFT_MAX; i <= SHIFT_MAX; i++) {
        if (((int32_t)shifts[(i < 0) ? -i : i] * ((i < 0) ? -10000 : 10000)) == offset) {
            shift_index = i;
            return;
        }
    }
}

void channel_details_open(void)
{
    static bool registered;

    if (!registered) {
        registered = true;
        power_off_save_register(power_off_save);
    }
    active = false; // true last: the power off's save (input task) never sees edit without its original
    ref = channel_details_current_ref();
    digit_entry_stop(&entry);
    entry_open = false;
    edit = (ref < 0) ? vfo_screen_vfo(-1 - ref) : ((ref > 0) ? channel_screen_edit() : NULL);
    if (edit == NULL) {
        ref = 0;
        memset(&original, 0, sizeof(original));
        edit = &original; // nothing to change: shown empty, never written
        return;
    }
    memcpy(&original, edit, sizeof(original));

    codeplug_name_to_string(edit->name, name, NAME_LENGTH);
    name_editable = !is_vfo();
    text_entry_start(&name_entry, name, NAME_LENGTH, false);
    active = true;
}

// Pushed: on the item arg - 1 (the grid's), else the first; back on top: where it was
static void enter(void *arg)
{
    if (arg) {
        *selected() = (int)(uintptr_t)arg - 1;
    }
    channel_details_open();
}

// The name (no empty one, as the CPS: then the one it had), and the channel into the codeplug when it changed
static void save(void)
{
    if (ref == 0) {
        return;
    }
    text_entry_commit(&name_entry);
    if (name_editable && (name[0] != '\0')) {
        memset(edit->name, 0xFF, NAME_LENGTH);
        memcpy(edit->name, name, strlen(name));
    }
    if (memcmp(edit, &original, sizeof(original)) == 0) {
        return;
    }
    if (is_vfo()) {
        if ((edit->contact != original.contact) || (edit->rx_group_list != original.rx_group_list)) {
            tx_target_vfo_forget(-1 - ref); // the new contact used, not a TG picked before (#516)
        }
        if ((edit->flag2 ^ original.flag2) & FLAG2_TIMESLOT_2) { // the new timeslot used, not one set with * (#516)
            tx_target_vfo_set_timeslot(-1 - ref, (edit->flag2 & FLAG2_TIMESLOT_2) ? 2 : 1);
        }
        vfo_screen_save(-1 - ref);
    } else {
        codeplug_write_channel(ref, edit);
    }
    memcpy(&original, edit, sizeof(original));
}

// Switched off on this screen: written as leaving it does
static void power_off_save(void)
{
    if (active) {
        save();
    }
}

void channel_details_close(void)
{
    active = false;
    save();
    channel_actions_close();
}

static void leave(void)
{
    ui_timer_stop();
    channel_details_close();
}

/* For the channel grid (channel_grid.c): its tiles are these items, changed as here */

// The grid's items in their order; those the channel's mode has no use for (N/A) are left out
static const uint8_t grid_items[] = {
    ITEM_POWER,     ITEM_MODE,     ITEM_SQUELCH,   ITEM_BANDWIDTH, ITEM_RX_CSS,    ITEM_TX_CSS,  ITEM_TIMESLOT,
    ITEM_COLOUR_CODE, ITEM_CONTACT, ITEM_TG_LIST,  ITEM_RATE, ITEM_P25_TRUNK, ITEM_STEP,    ITEM_TOT,
    ITEM_VOX,       ITEM_ZONE_SKIP, ITEM_ALL_SKIP, ITEM_RX_ONLY,   ITEM_APRS,
};

int channel_details_grid_items(uint8_t *items, int max)
{
    int count = 0;

    for (size_t i = 0; (i < sizeof(grid_items)) && (count < max); i++) {
        char label[VALUE_SIZE];
        char value[VALUE_SIZE * 2];

        finding_na = true;
        format_item(grid_items[i], label, sizeof(label), value, sizeof(value));
        finding_na = false;
        if (strcmp(value, NA_MARK) != 0) {
            items[count++] = grid_items[i];
        }
    }
    return count + channel_actions_items(items + count, max - count); // then the radio's settings and the actions
}

void channel_details_format(int item, char *label, size_t label_size, char *value, size_t value_size)
{
    if (channel_actions_owns(item)) {
        channel_actions_format(item, label, label_size, value, value_size);
        return;
    }
    format_item(item, label, label_size, value, value_size);
}

static void follow_vfo(void);

void channel_details_change(int item, int direction)
{
    if (channel_actions_owns(item)) {
        channel_actions_change(item, direction);
        follow_vfo();
        return;
    }
    change(item, direction, false, 0);
}

// The value an item would have after steps changes (the channel and the shift put back after)
void channel_details_preview(int item, int steps, char *value, size_t value_size)
{
    codeplug_channel_t now = *edit;
    int shift = shift_index;
    char label[VALUE_SIZE];

    if (channel_actions_owns(item)) {
        channel_actions_preview(item, steps, value, value_size);
        return;
    }

    for (int n = 0; n < ((steps < 0) ? -steps : steps); n++) {
        change(item, (steps > 0) ? 1 : -1, false, 0);
    }
    format_item(item, label, sizeof(label), value, value_size);
    *edit = now;
    shift_index = shift;
}

static codeplug_channel_t marked; // channel_details_mark()

// VFO A / B changed on the grid: the VFO left written, the other one edited from now on (Undo puts back the VFO in
// use, channel_actions_back_to_mark(), not this one's values)
static void follow_vfo(void)
{
    if ((ref < 0) && (channel_details_current_ref() != ref)) {
        active = false; // as channel_details_close(): the power off's save not run with this one
        save();
        channel_details_open();
        marked = *edit;
    }
}

void channel_details_mark(void)
{
    marked = *edit;
    channel_actions_mark();
}

// A memory channel's skip flags as stored; -1: not one, or not read
static int stored_skips(void)
{
    codeplug_channel_t stored;

    return ((ref > 0) && codeplug_get_channel(ref, &stored)) ? (stored.flag4 & (FLAG4_ZONE_SKIP | FLAG4_ALL_SKIP)) : -1;
}

static void take_skips(codeplug_channel_t *c, uint8_t moved, uint8_t now)
{
    c->flag4 = (uint8_t)((c->flag4 & ~moved) | (now & moved));
}

// The Lockout tile writes a memory channel's skip flags itself: the ones it changed are taken into the edit (and into
// what it is compared with and Undo's mark), else leaving after another change writes the old ones back
bool channel_details_set_lockout(lockout_t state)
{
    int before = stored_skips();
    bool done = lockouts_set_current(state);
    int after = stored_skips();

    if ((before >= 0) && (after >= 0) && (before != after)) {
        uint8_t moved = (uint8_t)(before ^ after);

        take_skips(edit, moved, (uint8_t)after);
        take_skips(&original, moved, (uint8_t)after);
        take_skips(&marked, moved, (uint8_t)after);
    }
    return done;
}

void channel_details_back_to_mark(void)
{
    *edit = marked;
    channel_actions_back_to_mark();
}

bool channel_details_is_bool(int item)
{
    return channel_actions_owns(item) ? channel_actions_is_bool(item) : item_is_bool(item);
}

/* The grid's frequency cards: RX and TX */

_Static_assert((ITEM_RX == CHANNEL_DETAILS_RX) && (ITEM_TX == CHANNEL_DETAILS_TX), "channel_details.h");

void channel_details_frequency(bool tx, char *frequency, size_t frequency_size, char *offset, size_t offset_size)
{
    int32_t diff = (int32_t)(edit->tx_freq - edit->rx_freq); // 10 Hz
    uint32_t size = (uint32_t)((diff < 0) ? -diff : diff);
    char sign = (diff < 0) ? '-' : '+';

    digit_entry_format_frequency(tx ? edit->tx_freq : edit->rx_freq, frequency, frequency_size);
    if (!tx || (diff == 0)) {
        offset[0] = '\0';
    } else if ((size % 100000) == 0) {
        snprintf(offset, offset_size, "%c%luM", sign, (unsigned long)(size / 100000));
    } else {
        snprintf(offset, offset_size, "%c%lu.%03luM", sign, (unsigned long)(size / 100000),
                 (unsigned long)((size % 100000) / 100));
    }
}

void channel_details_step_frequency(bool tx, int direction)
{
    if (tx) {
        apply_shift(direction);
        return;
    }
    uint32_t rx = vfo_screen_step_frequency(edit, edit->rx_freq, direction);
    uint32_t tx_freq = edit->tx_freq + (rx - edit->rx_freq); // along, the offset kept

    if (!codeplug_frequency_is_valid(rx)) {
        return;
    }
    edit->rx_freq = rx;
    if (codeplug_frequency_is_valid(tx_freq)) {
        edit->tx_freq = tx_freq;
    }
}

bool channel_details_frequency_key(bool tx, const ui_event_t *ev)
{
    int digit = ui_key_digit(ev->key);
    bool press = (ev->type == UI_EVENT_KEY_PRESS);

    if (!entry_open && !digit_entry_active(&entry)) { // a digit (no frequency under 100 MHz) or the menu key starts it
        if (!press || !((digit > 0) || ((digit < 0) && (ev->key == UI_KEY_GREEN))) || (ev->modifiers != 0)) {
            return false;
        }
        entry = (digit_entry_t){.max = DIGITS, .dot_after = FREQ_DOT_AFTER, .zero_fill = true};
        entry_item = tx ? ITEM_TX : ITEM_RX;
        entry_keeps_offset = true;
        entry_open = true;
        if (digit < 0) {
            return true;
        }
    }
    if ((entry.count == 0) && (digit == 0)) {
        return true; // no frequency under 100 MHz
    }
    if (!digit_entry_handle(&entry, ev, entry_set) && (entry.count == 0)) {
        // nothing typed: the menu key or the back key ends it
        if ((press && (ev->key == UI_KEY_GREEN)) || ((ev->type == UI_EVENT_KEY_RELEASE) && (ev->key == UI_KEY_RED))) {
            entry_open = false;
        }
        return true;
    }
    if ((entry.count == 0) && (ev->key != UI_KEY_LEFT)) { // set, or the back key: done
        entry_open = false;
    }
    return true;
}

const digit_entry_t *channel_details_frequency_entry(bool tx)
{
    if ((!entry_open && !digit_entry_active(&entry)) || (entry_item != (tx ? ITEM_TX : ITEM_RX))) {
        return NULL;
    }
    return &entry;
}

void channel_details_heading(char *title, size_t title_size, char *frequency, size_t frequency_size, char *mode,
                             size_t mode_size)
{
    char label[VALUE_SIZE];

    format_item(ITEM_NAME, label, sizeof(label), title, title_size);
    digit_entry_format_frequency(edit->rx_freq, frequency, frequency_size);
    snprintf(mode, mode_size, "%s", codeplug_mode_name(edit->mode));
}

static bool handle(const ui_event_t *ev)
{
    int item = *selected();
    int digit = ui_key_digit(ev->key);
    bool press = ((ev->type == UI_EVENT_KEY_PRESS) || (ev->type == UI_EVENT_KEY_REPEAT));

    if (ref == 0) {
        list_handle_back(ev);
        return false;
    }
    if (handle_entry(ev)) {
        return true;
    }
    if ((item == ITEM_NAME) && name_editable && !(ev->modifiers & UI_MODIFIER_SK2 && (ui_key_digit(ev->key) >= 0)) &&
        text_entry_handle(&name_entry, ev)) {
        return true;
    }

    if (ev->type == UI_EVENT_ROTARY) {
        if (item == ITEM_NAME) {
            return false; // the rotary changes values, the name isn't one
        }
        for (int n = 0; n < ((ev->steps < 0) ? -ev->steps : ev->steps); n++) {
            change(item, ((ev->steps > 0) ? 1 : -1), false, 0);
        }
        return true;
    }

    if ((ev->type == UI_EVENT_KEY_PRESS) && (ev->key == UI_KEY_GREEN)) { // the name typed ends (save(): none empty)
        text_entry_commit(&name_entry);
        return true;
    }

    if ((ev->type == UI_EVENT_KEY_PRESS) && (digit >= 0) && !(ev->modifiers & UI_MODIFIER_SK2)) {
        if ((item == ITEM_COLOUR_CODE) && is_p25()) { // the NAC typed in hex (#474): 2 / 3 tapped give A - F
            entry = (digit_entry_t){.max = NAC_DIGITS, .hex = true};
            entry_item = item;
            entry_keeps_offset = false;
            return digit_entry_handle(&entry, ev, entry_set);
        }
        if (is_number_item(item) && ((item == ITEM_DMR_ID) || (digit != 0))) { // no frequency under 100 MHz
            bool id = (item == ITEM_DMR_ID);

            entry = (digit_entry_t){.max = DIGITS, .dot_after = (id ? 0 : FREQ_DOT_AFTER), .zero_fill = !id};
            entry_item = item;
            entry_keeps_offset = false;
            return digit_entry_handle(&entry, ev, entry_set);
        }
        if (!is_number_item(item)) { // elsewhere a digit jumps to the row of that number (list.c's)
            int index = list_digit_jump(digit, ITEM_COUNT);

            if (index >= 0) {
                *selected() = index;
            }
            return true;
        }
        return false;
    }

    if (press && ((ev->key == UI_KEY_LEFT) || (ev->key == UI_KEY_RIGHT))) {
        change(item, ((ev->key == UI_KEY_RIGHT) ? 1 : -1), (ev->type == UI_EVENT_KEY_REPEAT), ev->modifiers);
        return true;
    }

    if (press && ((ev->key == UI_KEY_UP) || (ev->key == UI_KEY_DOWN))) {
        text_entry_commit(&name_entry);
        *selected() = (item + ((ev->key == UI_KEY_DOWN) ? 1 : (ITEM_COUNT - 1))) % ITEM_COUNT;
        return true;
    }

    list_handle_back(ev); // leave() writes it; held: home
    return false;
}

// The number being entered on a card as the VFO's frequencies: its name in the top-left corner, entered digits, unlit
// zeros, the next one underlined. A frequency in the VFO's digits on the receive or transmit colour, "MHz" in the
// top-right corner; the DMR ID large on the accent colour (as number_entry.c's)
static void draw_entry(int item)
{
    const int32_t card_y = HEADER_LINE_Y + 6;
    const int32_t card_h = 68;
    bool id = (item == ITEM_DMR_ID) || (item == ITEM_COLOUR_CODE); // a number, not a frequency (the ID, the NAC)
    // a frequency: after the card's colour edge (the frequency cards only have one), the ID on a plain card
    const int32_t x = id ? (WIDGET_SAFE + 10) : (WIDGET_SAFE + CARD_EDGE + 8);
    theme_colour_t colour = id ? THEME_COLOUR_ACCENT : ((item == ITEM_TX) ? THEME_COLOUR_TX : THEME_COLOUR_RX);

    bars_draw_title(text(TEXT_CHANNEL_DETAILS), NULL);
    card_draw(card_y, card_y + card_h, CARD_RADIUS, !id, theme_colour(colour));
    const char *title = (item == ITEM_COLOUR_CODE) ? "NAC"
                        : id                       ? text(TEXT_DMR_ID)
                                                   : text((item == ITEM_TX) ? TEXT_UI_TX : TEXT_UI_RX);
    draw_text(x, card_y + 3, title, &font_roboto12_bold, FONT_ALIGN_LEFT, colour);
    if (id) {
        digit_entry_draw(&entry, x, card_y + 10); // roboto44: the digits' baseline 51 rows down the card
    } else {
        draw_text(FB_WIDTH - WIDGET_SAFE - 8, card_y + 3, "MHz", FREQ_UNIT_FONT, FONT_ALIGN_RIGHT,
                  THEME_COLOUR_TEXT_DIM);
        (void)digit_entry_draw_freq(&entry, x, card_y + 51 - FREQ_STYLE_VFO.large->ascent, &FREQ_STYLE_VFO);
    }
    bars_draw_keys(text(TEXT_UI_OK), text(TEXT_UI_DELETE));
}

static void draw(void)
{
    int current = *selected();
    char position[16];

    if (ref == 0) {
        bars_draw_title(text(TEXT_CHANNEL_DETAILS), NULL);
        list_view_draw_text(text(TEXT_NONE), NULL, THEME_COLOUR_TEXT_LABEL);
        bars_draw_keys(NULL, text(TEXT_UI_BACK));
        return;
    }
    if (digit_entry_active(&entry)) {
        draw_entry(current);
        return;
    }

    snprintf(position, sizeof(position), "%d/%d", current + 1, ITEM_COUNT);
    bars_draw_title(text(TEXT_CHANNEL_DETAILS), position);
    bool adjustable = false;

    int32_t rows = list_view_rows_shown();

    for (int row = 0; row < rows; row++) {
        int item = list_row_index_n(row, current, ITEM_COUNT, rows);
        if (item < 0) {
            break;
        }
        char label[VALUE_SIZE];
        char value[VALUE_SIZE * 2];

        format_item(item, label, sizeof(label), value, sizeof(value));

        list_view_row_t data = {
            .icon = ICONS_COUNT,
            .name = label,
            .value = value,
            .selected = (item == current),
            .adjustable = (item != ITEM_NAME) && (item != ITEM_DMR_ID) && (strcmp(value, text(TEXT_N_A)) != 0),
            .is_bool = item_is_bool(item),
            .number = list_row_number(item),
            .cursor =
                (((item == ITEM_NAME) && (item == current) && name_editable) ? text_entry_cursor(&name_entry, 0) : 0),
        };

        adjustable |= data.selected && data.adjustable;
        list_view_draw_row_shown(row, &data);
    }

    bars_hint_t arrows = {BARS_KEY_ARROWS, text(TEXT_UI_MOVE)};
    bars_hint_t right = {adjustable ? BARS_KEY_KNOB : BARS_KEY_BACK, text(adjustable ? TEXT_UI_CHANGE : TEXT_UI_BACK)};

    bars_draw_hints(NULL, &arrows, &right);
}

const ui_screen_t channel_details_screen = {
    .enter = enter,
    .leave = leave,
    .handle = handle,
    .draw = draw,
};
