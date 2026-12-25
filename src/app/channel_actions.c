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
 * OpenDMR: the channel grid's settings and actions after the channel's own (channel_actions.h; were the quick menus,
 * uiChannelMode.c and uiVFOMode.c uiXModeQuickMenu()). The knob changes a setting, in use at once (the radio follows
 * after the event: ui_tune()), saved when the grid is left; the menu key does an action. "VFO --> Channel" and
 * "VFO --> New Chan" ask first.
 *
 * The filters, CC scan and TS filter are the settings the radio and the DMR engine use; talkaround is the channel
 * screen's (it transmits on the receive frequency); the tone scan tile starts the VFO's tone scan (vfo_screen.c);
 * distance sort orders the channels of a zone by distance, not "all channels" (channel_screen.c).
 */

#include <stdio.h>
#include <string.h>
#include "util.h"
#include "text.h"
#include "menus.h"
#include "settings.h"
#include "codeplug.h"
#include "vfo_screen.h"
#include "channel_screen.h"
#include "lockouts.h"
#include "sound.h"
#include "channel_details.h"
#include "channel_actions.h"
#include "dual_watch.h"
#include "ident_screen.h"
#include "tetra_radio.h"

// Bits of settings.bitfield_options (the main firmware's BIT_x)
#define BIT_DUAL_WATCH    (1UL << 10) // BIT_DUAL_WATCH
#define BIT_DISTANCE_SORT (1UL << 20) // BIT_SORT_CHANNEL_DISTANCE

#define CC_FILTER       0x01 // settings.dmr_cc_ts_filter
#define TS_FILTER       0x02
#define ANALOG_FILTERS  2 // none, the tone (CTCSS or DCS)
#define DMR_FILTERS     4 // none, TG, Ct, TGL
#define TONE_SCAN_TYPES 4 // all, CTCSS, DCS, iDCS
#define NAME_OFFSET     CODEPLUG_NAME_LENGTH // channel <-> VFO copies keep the name (the first 16 bytes)
#define STORED_SIZE     56

enum {
    A_DUAL_WATCH = CHANNEL_ACTIONS_FIRST,
    A_FILTER,
    A_DMR_FILTER,
    A_CC_SCAN,
    A_TS_FILTER,
    A_TALKAROUND,
    A_DISTANCE_SORT,
    A_LOCKOUT, // the channel / VFO frequency locked out of the scans (lockouts.c): off / temp / permanent
    A_VFO_AB,
    A_TONE_SCAN,
    A_SCAN_LOW, // the VFO's scan limits (vfo_screen.c scan): the RX frequency
    A_SCAN_HIGH,
    A_SWAP,
    A_RX_TO_TX,
    A_TX_TO_RX,
    A_CHANNEL_TO_VFO,
    A_VFO_TO_CHANNEL,
    A_VFO_TO_NEW,
    A_ADD_TO_ZONE, // append this channel to a zone (channels, not a VFO)
    A_DETAILS,     // the channel details screen: every item of the channel or VFO
    A_IDENTIFY,    // the VFO's digital mode identified (ident_screen.c, #573)
    A_TETRA_VOICE, // a TETRA call's speech played (tetra_radio.c): not saved, off at power on
    A_END
};

// Their order on the grid, after the channel's own tiles: first the ones a channel and a VFO share, in the same
// places on both, then the channel's or the VFO's own settings, then the actions
static const uint8_t channel_items[] = {A_DUAL_WATCH,     A_TETRA_VOICE,    A_FILTER,       A_DMR_FILTER,  A_CC_SCAN,
                                        A_TS_FILTER,      A_LOCKOUT,        A_TALKAROUND,   A_DISTANCE_SORT,
                                        A_ADD_TO_ZONE,    A_CHANNEL_TO_VFO, A_VFO_TO_CHANNEL, A_DETAILS};
static const uint8_t vfo_items[] = {A_DUAL_WATCH, A_TETRA_VOICE, A_FILTER,    A_DMR_FILTER, A_CC_SCAN,    A_TS_FILTER,
                                    A_LOCKOUT,    A_VFO_AB,      A_TONE_SCAN, A_SCAN_LOW,   A_SCAN_HIGH,  A_SWAP,
                                    A_RX_TO_TX,   A_TX_TO_RX,    A_IDENTIFY,  A_VFO_TO_NEW, A_DETAILS};

static const char *const dmr_filter_names[DMR_FILTERS] = {NULL, "TG", "Ct", "TGL"};
static const char *const tone_scan_names[TONE_SCAN_TYPES] = {NULL, "CTCSS", "DCS", "iDCS"};

static uint8_t tone_scan_type = 0; // kept, as the main firmware's toneScanCSS
static bool talkaround = false;
static codeplug_channel_t channel; // not on the UI task stack
static settings_t marked;          // channel_actions_mark()
static bool marked_talkaround;
static bool marked_tetra_voice;
static uint8_t marked_tone_scan_type;

bool channel_actions_talkaround(void)
{
    return talkaround;
}

bool channel_actions_owns(int item)
{
    return (item >= CHANNEL_ACTIONS_FIRST) && (item < A_END);
}

static int ref(void)
{
    return channel_details_current_ref();
}

static bool in_all_channels(void)
{
    return settings.current_zone == (codeplug_zone_count() - 1);
}

// The channel of the channel screen, into the static channel; false: none
static bool load_channel(void)
{
    return (ref() > 0) && codeplug_get_channel(ref(), &channel);
}

static bool tone_scan_possible(void)
{
    return vfo_screen_vfo(vfo_screen_current())->mode == CODEPLUG_MODE_FM;
}

// the channel or VFO is TETRA (its voice tile)
static bool tetra_here(void)
{
    if (ref() < 0) {
        return vfo_screen_vfo(vfo_screen_current())->mode == CODEPLUG_MODE_TETRA;
    }
    return load_channel() && (channel.mode == CODEPLUG_MODE_TETRA);
}

static bool talkaround_possible(void)
{
    return load_channel() && (channel.tx_freq != channel.rx_freq);
}

static uint8_t dmr_filter(void)
{
    return (settings.dmr_destination_filter < DMR_FILTERS) ? settings.dmr_destination_filter : 0;
}

// The VFO's RX frequency as its scan low or high limit; the other one if they would cross (scan_range())
static void scan_limit(int item)
{
    int number = vfo_screen_current();
    uint32_t rx = vfo_screen_vfo(number)->rx_freq;
    uint32_t *low = &settings.vfo_scan_low[number];
    uint32_t *high = &settings.vfo_scan_high[number];

    if (item == A_SCAN_LOW) {
        *low = rx;
    } else {
        *high = rx;
    }
    if ((*low != 0) && (*high != 0) && (*low > *high)) {
        uint32_t t = *low;

        *low = *high;
        *high = t;
    }
    settings_changed();
}

void channel_actions_change(int item, int direction)
{
    bool on = (direction > 0);

    switch (item) {
        case A_FILTER:
            settings.analog_filter_level = (uint8_t)(on ? (ANALOG_FILTERS - 1) : 0);
            break;
        case A_DMR_FILTER:
            if (on ? (dmr_filter() < (DMR_FILTERS - 1)) : (dmr_filter() > 0)) {
                settings.dmr_destination_filter = (uint8_t)(dmr_filter() + direction);
            }
            break;
        case A_CC_SCAN: // CC scan on: the CC filter off
            settings.dmr_cc_ts_filter = (uint8_t)(on ? (settings.dmr_cc_ts_filter & ~CC_FILTER)
                                                     : (settings.dmr_cc_ts_filter | CC_FILTER));
            break;
        case A_TS_FILTER:
            settings.dmr_cc_ts_filter = (uint8_t)(on ? (settings.dmr_cc_ts_filter | TS_FILTER)
                                                     : (settings.dmr_cc_ts_filter & ~TS_FILTER));
            break;
        case A_LOCKOUT: { // off, temp, permanent; at once (the codeplug, the saved list), not in the settings
            int state = (int)lockouts_current() + direction;

            if ((state >= LOCKOUT_OFF) && (state <= LOCKOUT_PERMANENT)) {
                ui_key_beep(channel_details_set_lockout((lockout_t)state) ? SOUND_KEY : SOUND_ERROR);
            }
            return;
        }
        case A_TALKAROUND:
            talkaround = (on && talkaround_possible());
            return;
        case A_TETRA_VOICE:
            tetra_radio_set_voice(on);
            return;
        case A_DISTANCE_SORT:
            settings_set_option(BIT_DISTANCE_SORT, on && !in_all_channels());
            break;
        case A_DUAL_WATCH: // shown when the home screen is back on top
            if (on != dual_watch_is_on()) {
                dual_watch_set(on);
            }
            return;
        case A_VFO_AB:
            settings.current_vfo_number = (uint8_t)(on ? 1 : 0);
            break;
        case A_TONE_SCAN:
            if (tone_scan_possible() && (on ? (tone_scan_type < (TONE_SCAN_TYPES - 1)) : (tone_scan_type > 0))) {
                tone_scan_type = (uint8_t)(tone_scan_type + direction);
            }
            return;
        case A_SCAN_LOW:
        case A_SCAN_HIGH: // up: the RX frequency, as the menu key; down: none again (the scan takes the RX band)
            if (on) {
                scan_limit(item);
                return;
            }
            ((item == A_SCAN_LOW) ? settings.vfo_scan_low : settings.vfo_scan_high)[vfo_screen_current()] = 0;
            break;
        default:
            return;
    }
    settings_changed();
}

static void vfo_frequencies(int item)
{
    int number = vfo_screen_current();
    codeplug_channel_t *v = vfo_screen_vfo(number);
    uint32_t rx = v->rx_freq;

    if (item == A_SWAP) {
        v->rx_freq = v->tx_freq;
        v->tx_freq = rx;
    } else if (item == A_RX_TO_TX) {
        v->tx_freq = v->rx_freq;
    } else {
        v->rx_freq = v->tx_freq;
    }
    vfo_screen_save(number);
}

// The channel screen's channel into the VFO in use, without its name, then the VFO screen
static void channel_to_vfo(int number_ref)
{
    int number = vfo_screen_current();

    if ((number_ref <= 0) || !codeplug_get_channel(number_ref, &channel)) {
        return;
    }
    memcpy((uint8_t *)vfo_screen_vfo(number) + NAME_OFFSET, (uint8_t *)&channel + NAME_OFFSET,
           STORED_SIZE - NAME_OFFSET);
    vfo_screen_save(number);
    vfo_screen_show();
}

// The VFO in use into the channel of the channel screen, without its name (validateOverwriteChannel())
static void vfo_to_channel(int number_ref)
{
    if ((number_ref <= 0) || !codeplug_get_channel(number_ref, &channel)) {
        return;
    }
    memcpy((uint8_t *)&channel + NAME_OFFSET, (uint8_t *)vfo_screen_vfo(vfo_screen_current()) + NAME_OFFSET,
           STORED_SIZE - NAME_OFFSET);
    codeplug_write_channel(number_ref, &channel);
}

// The VFO in use as a new channel "New channel N" (validateNewChannel()), then the channel screen. The new channel
// is in "all channels"; when a real zone is selected it is appended to it too, so it is reachable from there.
static void vfo_to_new_channel(void)
{
    char name[CODEPLUG_NAME_LENGTH + 8];
    int number = CODEPLUG_CHANNELS_MIN;

    while ((number <= CODEPLUG_CHANNELS_MAX) && codeplug_channel_in_use(number)) {
        number++;
    }
    memcpy(&channel, vfo_screen_vfo(vfo_screen_current()), sizeof(channel));
    channel.libre_dmr_power = (uint8_t)(settings.tx_power_level + 1); // a new channel: the default power
    snprintf(name, sizeof(name), "%s %d", text(TEXT_NEW_CHANNEL), number);
    memset(channel.name, 0xFF, CODEPLUG_NAME_LENGTH);
    memcpy(channel.name, name, MIN(strlen(name), (size_t)CODEPLUG_NAME_LENGTH));
    number = codeplug_write_new_channel(&channel);
    if (number > 0) {
        if (!in_all_channels()) {
            if (codeplug_add_channel_to_zone(settings.current_zone, number)) {
                channel_screen_zone_changed();
            } else {
                ui_key_beep(SOUND_ERROR);
            }
        }
        vfo_screen_leave();
    }
}

bool channel_actions_is_action(int item)
{
    return (item == A_TONE_SCAN) || (item == A_SCAN_LOW) || (item == A_SCAN_HIGH) || (item >= A_SWAP);
}

const char *channel_actions_confirm_text(int item)
{
    return text((item == A_VFO_TO_NEW) ? TEXT_NEW_CHANNEL : TEXT_OVERWRITE_QM);
}

bool channel_actions_run(int item, bool confirmed)
{
    int number_ref = ref();

    if (((item == A_VFO_TO_CHANNEL) || (item == A_VFO_TO_NEW)) && !confirmed) {
        return false;
    }
    switch (item) {
        case A_SWAP:
        case A_RX_TO_TX:
        case A_TX_TO_RX: // on the VFO the grid edits: seen on its cards at once
            vfo_frequencies(item);
            return true;
        case A_SCAN_LOW:
        case A_SCAN_HIGH:
            scan_limit(item);
            return true;
        case A_DETAILS:
            ui_push(&channel_details_screen, NULL);
            return true;
        case A_TONE_SCAN:
            if (!tone_scan_possible()) {
                return true;
            }
            break;
        default:
            break;
    }
    ui_pop(); // the grid closed first: what it changed written, the channel screen under what comes next
    switch (item) {
        case A_TONE_SCAN:
            vfo_screen_tone_scan(tone_scan_type);
            break;
        case A_CHANNEL_TO_VFO:
            channel_to_vfo(number_ref);
            break;
        case A_VFO_TO_CHANNEL:
            vfo_to_channel(number_ref);
            break;
        case A_VFO_TO_NEW:
            vfo_to_new_channel();
            break;
        case A_IDENTIFY:
            ident_screen_open();
            break;
        case A_ADD_TO_ZONE:
            if (number_ref > 0) {
                zone_list_add_to(number_ref);
            } else {
                ui_key_beep(SOUND_ERROR);
            }
            break;
        default:
            break;
    }
    return true;
}

static const char *on_off(bool on)
{
    return text(on ? TEXT_ON : TEXT_OFF);
}

bool channel_actions_is_bool(int item)
{
    return (item == A_CC_SCAN) || (item == A_TS_FILTER) || (item == A_DUAL_WATCH) || (item == A_TALKAROUND) ||
           (item == A_DISTANCE_SORT) || (item == A_TETRA_VOICE);
}

void channel_actions_format(int item, char *label, size_t label_size, char *value, size_t value_size)
{
    static const struct {
        uint8_t item;
        text_id_t label;
    } labels[] = {
        {A_DUAL_WATCH, TEXT_TILE_DUAL_WATCH},       {A_FILTER, TEXT_FILTER},
        {A_DMR_FILTER, TEXT_DMR_FILTER},       {A_CC_SCAN, TEXT_DMR_CC_SCAN},
        {A_TS_FILTER, TEXT_DMR_TS_FILTER},     {A_TALKAROUND, TEXT_TALKAROUND},
        {A_DISTANCE_SORT, TEXT_DISTANCE_SORT}, {A_LOCKOUT, TEXT_SCAN_LOCKOUT},
        {A_TONE_SCAN, TEXT_TONE_SCAN},         {A_SCAN_LOW, TEXT_SCAN_LOW},
        {A_SCAN_HIGH, TEXT_SCAN_HIGH},         {A_CHANNEL_TO_VFO, TEXT_CHANNELTOVFO},
        {A_VFO_TO_CHANNEL, TEXT_VFOTOCHANNEL}, {A_VFO_TO_NEW, TEXT_VFOTONEWCHANNEL},
        {A_ADD_TO_ZONE, TEXT_TILE_ADD_TO_ZONE},     {A_DETAILS, TEXT_TILE_DETAILS},
        {A_IDENTIFY, TEXT_IDENTIFY},           {A_TETRA_VOICE, TEXT_TETRA_VOICE},
    };
    const char *shown = "";

    label[0] = '\0';
    for (size_t i = 0; i < (sizeof(labels) / sizeof(labels[0])); i++) {
        if (labels[i].item == item) {
            snprintf(label, label_size, "%s", text(labels[i].label));
        }
    }
    switch (item) {
        case A_VFO_AB:
            snprintf(label, label_size, "VFO");
            shown = (settings.current_vfo_number == 0) ? "A" : "B";
            break;
        case A_SWAP:
            snprintf(label, label_size, "Tx <-> Rx");
            break;
        case A_RX_TO_TX:
            snprintf(label, label_size, "Rx -> Tx");
            break;
        case A_TX_TO_RX:
            snprintf(label, label_size, "Tx -> Rx");
            break;
        case A_FILTER:
            shown = text((settings.analog_filter_level != 0) ? TEXT_UI_TONE : TEXT_NONE);
            break;
        case A_DMR_FILTER:
            shown = (dmr_filter() ? dmr_filter_names[dmr_filter()] : text(TEXT_NONE));
            break;
        case A_CC_SCAN:
            shown = on_off(!(settings.dmr_cc_ts_filter & CC_FILTER));
            break;
        case A_TS_FILTER:
            shown = on_off(settings.dmr_cc_ts_filter & TS_FILTER);
            break;
        case A_LOCKOUT:
            shown = (lockouts_current() == LOCKOUT_TEMP)        ? text(TEXT_LOCKOUT_TEMP)
                    : (lockouts_current() == LOCKOUT_PERMANENT) ? text(TEXT_LOCKOUT_SAVED)
                                                                : text(TEXT_OFF);
            break;
        case A_TALKAROUND:
            shown = (talkaround_possible() ? on_off(talkaround) : text(TEXT_N_A));
            break;
        case A_DISTANCE_SORT:
            shown = (in_all_channels() ? text(TEXT_N_A) : on_off(settings.bitfield_options & BIT_DISTANCE_SORT));
            break;
        case A_DUAL_WATCH:
            shown = on_off(dual_watch_is_on());
            break;
        case A_TETRA_VOICE:
            shown = on_off(tetra_radio_voice());
            break;
        case A_TONE_SCAN:
            shown = (!tone_scan_possible() ? text(TEXT_N_A)
                                           : (tone_scan_type ? tone_scan_names[tone_scan_type] : text(TEXT_ALL)));
            break;
        case A_SCAN_LOW:
        case A_SCAN_HIGH: { // the limit now
            uint32_t f = ((item == A_SCAN_LOW) ? settings.vfo_scan_low : settings.vfo_scan_high)[vfo_screen_current()];

            if (f == 0) {
                shown = text(TEXT_NONE);
            } else {
                snprintf(value, value_size, "%lu.%03lu", (unsigned long)(f / 100000),
                         (unsigned long)((f % 100000) / 100));
                return;
            }
            break;
        }
        default:
            break;
    }
    snprintf(value, value_size, "%s", shown);
}

int channel_actions_items(uint8_t *items, int max)
{
    bool vfo = (ref() < 0);
    const uint8_t *list = vfo ? vfo_items : channel_items;
    size_t size = vfo ? sizeof(vfo_items) : sizeof(channel_items);
    int count = 0;

    if (ref() == 0) {
        return 0;
    }
    for (size_t i = 0; (i < size) && (count < max); i++) {
        bool of_use = ((list[i] != A_TALKAROUND) || talkaround_possible()) &&
                      ((list[i] != A_DISTANCE_SORT) || !in_all_channels()) &&
                      ((list[i] != A_TONE_SCAN) || tone_scan_possible()) &&
                      ((list[i] != A_TETRA_VOICE) || tetra_here());

        if (of_use) {
            items[count++] = list[i];
        }
    }
    return count;
}

void channel_actions_mark(void)
{
    marked = settings;
    marked_talkaround = talkaround;
    marked_tetra_voice = tetra_radio_voice();
    marked_tone_scan_type = tone_scan_type;
}

void channel_actions_back_to_mark(void)
{
    bool changed = (memcmp(&marked, &settings, sizeof(settings)) != 0);

    if (dual_watch_is_on() != ((marked.bitfield_options & BIT_DUAL_WATCH) != 0)) {
        dual_watch_set((marked.bitfield_options & BIT_DUAL_WATCH) != 0);
    }
    settings = marked;
    talkaround = marked_talkaround;
    tetra_radio_set_voice(marked_tetra_voice);
    tone_scan_type = marked_tone_scan_type;
    if (changed) {
        settings_changed();
    }
}

// The settings only: the lockout is written as it changes, the dual watch saved: their next values worked out
void channel_actions_preview(int item, int steps, char *value, size_t value_size)
{
    settings_t now = settings;
    bool now_talkaround = talkaround;
    uint8_t now_tone_scan_type = tone_scan_type;
    char label[32];

    if (item == A_LOCKOUT) {
        int state = (int)lockouts_current() + steps;

        state = (state < LOCKOUT_OFF) ? LOCKOUT_OFF : ((state > LOCKOUT_PERMANENT) ? LOCKOUT_PERMANENT : state);
        snprintf(value, value_size, "%s",
                 (state == LOCKOUT_TEMP)        ? text(TEXT_LOCKOUT_TEMP)
                 : (state == LOCKOUT_PERMANENT) ? text(TEXT_LOCKOUT_SAVED)
                                                : text(TEXT_OFF));
        return;
    }
    if (item == A_DUAL_WATCH) {
        snprintf(value, value_size, "%s", on_off((steps == 0) ? dual_watch_is_on() : (steps > 0)));
        return;
    }
    if (item == A_TETRA_VOICE) {
        snprintf(value, value_size, "%s", on_off((steps == 0) ? tetra_radio_voice() : (steps > 0)));
        return;
    }
    if ((item == A_SCAN_LOW) || (item == A_SCAN_HIGH)) {
        steps = (steps > 0) ? 1 : steps; // up once: the RX frequency
    }
    for (int n = 0; n < ((steps < 0) ? -steps : steps); n++) {
        channel_actions_change(item, (steps > 0) ? 1 : -1);
    }
    channel_actions_format(item, label, sizeof(label), value, value_size);
    settings = now;
    talkaround = now_talkaround;
    tone_scan_type = now_tone_scan_type;
}

void channel_actions_close(void)
{
    settings_save_if_changed();
}
