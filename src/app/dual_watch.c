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
 * OpenDMR, screen: the dual watch (dual_watch.h). After OpenDM32 user_interface/uiDualWatch.c.
 *
 * Two paths, each any channel or VFO A / B (settings.dual_watch_path: a channel number, -1 VFO A, -2 VFO B; 0 is VFO A
 * for the first path, VFO B for the second), the same one twice allowed (both panels shown, one path watched).
 * Watched in turn, a dwell on
 * each; a carrier (FM) or timeslot sync (DMR) is checked for audio, then it stays on that path while the signal lasts
 * and DW_HANG_MS after it (the answer).
 *
 * The home screen with one more path watched (the user's design, 2026-11-25): one path is the selected one
 * (BIT_DW_TX_1 / _2), and it is the channel or VFO of the home screen under this one. Turned on there, that channel or
 * VFO is the selected path, on top; the other path is the other one of the last time (the same allowed). UP / DOWN
 * select the upper / lower path (the home screen goes to it). Every other key is the home screen's, done on it under
 * this screen (ui_handle_under()): the knob, LEFT / RIGHT, the digits, *, #, SK1 / SK2 with them, the left key (its
 * quick menu, where the dual watch is turned off; held: the main menu), the right key (channel <-> VFO, held: VFO
 * A / B).
 * A scan started there pauses the dual watch (the radio has one receiver): the home screen scans, the dual watch is
 * back when the scan stops (dual_watch_scan_ended(), on the channel it stopped on). The pause is in RAM only: the
 * option stays on, also over a power off during the scan (#198, #204). The dual watch key (KEYMAP_DUAL_WATCH, SK2 +
 * the right key unless set otherwise) turns it off ("Close" on its soft key while SK2 is held), and on from the home
 * screens. Off: the home screen is the selected path.
 *
 * The PTT: always on the selected path, the one chosen with UP / DOWN; a signal on the other path never moves it
 * (#574: the user's choice, not what is heard).
 *
 * A P25 trunking path (#459): its control channel heard (CC, as the home screen's) and its signal, measured while the
 * radio is on it and shown until it is watched again, so both stay on its card while the other path is listened to.
 */

#include <stdio.h>
#include <string.h>
#include "widgets.h"
#include "extra_options.h"
#include "draw.h"
#include "paint.h"
#include "fonts.h"
#include "icons.h"
#include "settings.h"
#include "codeplug.h"
#include "codeplug_text.h"
#include "systime.h"
#include "radio.h"
#include "dmr.h"
#include "frame_values.h"
#include "dmr_ids.h"
#include "last_heard.h"
#include "tones.h"
#include "text.h"
#include "channel_screen.h"
#include "channel_details.h"
#include "vfo_screen.h"
#include "lock_screen.h"
#include "keymap.h"
#include "tx_screen.h"
#include "tx_target.h"
#include "dual_watch.h"
#include "p25_radio.h"
#include "nxdn_id.h"

#define BIT_DUAL_WATCH    (1UL << 10) // BIT_DUAL_WATCH (BIT_UNUSED_1)
#define BIT_DW_TX_1       (1UL << 25) // the selected path: the first (neither, older settings: the first too)
#define BIT_DW_TX_2       (1UL << 26) // the second

#define DW_TICK_MS        10
#define DW_DWELL_FM_MS    135   // as the VFO dual watch of OpenGD77
#define DW_DWELL_DMR_MS   150   // the HR_C7000 needs a few timeslots to see a DMR signal
#define DW_DWELL_P25_MS   300   // a P25 control channel: its grants (TSDUs every 37.5 ms) once in sync
#define DW_SETTLE_MS      30    // after a change of frequency, before looking for a signal
#define DW_CHECK_FM_MS    500   // carrier seen: time for the squelch and the tone to open the audio
#define DW_CHECK_DMR_MS   1500  // sync seen: time for the voice (1 superframe + 1 timeslot, 4 times)
#define DW_HANG_MS        3000  // after the signal, on that path, for the answer
#define DW_REDRAW_RX_MS   250
#define DW_CC_SHOWN_MS    1500  // a trunking path's CC, after its control channel was last heard (2 dwells and more)
#define SQUELCH_MIN          1 // codeplug sql: 0 the band default, 1 .. 21: 0 .. 100 % (as the channel screen)
#define SQUELCH_PERCENT_STEP 5

// A path on a card (widgets.h): its edge in the receive colour while it receives, else in the accent colour when it is
// the selected one. Its lines, from the card's top (#220): the header (CH n; the transmit tag, the mode's box and the
// power on the right), the name large, the frequencies, the detail (TS / TG or the tones; the squelch on the right),
// the S meter's bar. A row left out (the frequencies hidden by the display options) gives its room to the name
#define CARD_TOP    38
#define CARD_H      116
#define CARD_STEP   122 // the second path's card from the first's top
#define IN_X        (WIDGET_SAFE + CARD_EDGE + 8)
#define IN_RIGHT    (FB_WIDTH - WIDGET_SAFE - 8)
#define ROWS_TOP    4
#define PILL_HEIGHT 18
#define METER_Y     105 // the bar, from the card's top
#define METER_H     6
enum { ROW_HEADER, ROW_NAME, ROW_FREQ, ROW_DETAIL, ROWS };
static const int16_t row_heights[ROWS] = {20, 32, 25, 22}; // the frequencies' row: room for their step marks (^)

typedef enum {
    STATE_WATCHING, // switching between the two paths
    STATE_CHECKING, // something on the path: does it open the audio
    STATE_RECEIVING,
    STATE_HANG // after the signal (or our transmission), staying on the path
} state_t;

typedef struct {
    codeplug_channel_t channel;
    uint32_t talk_group; // DMR: the contact of the channel, or the first of its RX group; the selected: its target
    char name[((CODEPLUG_NAME_LENGTH / 2) * 3) + 1]; // UTF-8: 8 Chinese characters (16 bytes of GB2312) need 24
    bool vfo;
    bool list_only; // receive only, on its TG list's first TG (tx_target_t list_only, #459): the list's name shown
    char list[((CODEPLUG_NAME_LENGTH / 2) * 3) + 1];
} path_t;

static path_t paths[2];
static uint16_t nxdn_src; // our NXDN ID, read with the paths (nxdn_id_get() reads the flash; path_target(): each event)
static int current = 0;
static state_t state = STATE_WATCHING;
static uint32_t state_ms;  // when the path was tuned, or the state started
static uint32_t tuned_ms;  // when the path was tuned
static uint32_t signal_ms; // the last time the signal was there
static uint32_t redraw_ms;
static bool opening = false;     // turned on: the home screen's channel or VFO becomes the selected path, on top
static bool transmitted = false; // the transmit screen was pushed: back from it, stay on that path
static bool sk2_held = false;    // the right soft key says "Close" (SK2 + the right key turns the dual watch off)
static bool scan_paused = false; // a scan started on the home screen: off until it stops, the option kept on
// The squelch of each channel path as it was on the home screen (changed with the keys there), kept while the dual
// watch is on (#175): the home screen forgets its changes when it goes to the other path. A VFO keeps its own
static struct {
    int16_t ref; // the channel; 0: none
    uint8_t sql;
} kept[2];
// The zone each channel path was picked in, to go back to it when the path is selected (#457). In RAM only (the
// settings keep the paths' channels): after a power off, the zone in use (channel_screen_select())
static int16_t path_zone[2] = {-1, -1};
// A path whose signal is on the air all the time, measured while the radio is on it: a P25 trunking path's control
// channel (#459: when it was last heard too), a TETRA cell's downlink (#721); for the frequency it was measured on (0:
// none). What the cards show of it, to redraw when that changes
static struct {
    uint32_t freq;
    uint32_t cc_ms; // 0: not heard
    int16_t dbm;
    bool cc_drawn;
    int8_t s_drawn; // S units, then over S9 in 10 dB steps
} trunk[2];

bool dual_watch_is_on(void)
{
    return ((settings.bitfield_options & BIT_DUAL_WATCH) != 0) && !scan_paused;
}

void dual_watch_set(bool on)
{
    scan_paused = false; // turned on or off (the quick menu) during a scan: as asked
    opening = on && !dual_watch_is_on();
    if (on != dual_watch_is_on()) {
        memset(kept, 0, sizeof(kept)); // on or off: the channels' squelch as they have it
    }
    settings_set_option(BIT_DUAL_WATCH, on);
    settings_changed(); // kept over power off (#176)
    settings_save_if_changed();
}

void dual_watch_scan_ended(void)
{
    ui_event_t ev = {.type = UI_EVENT_DATA, .what = UI_DATA_DUAL_WATCH};

    if (!scan_paused) {
        return;
    }
    scan_paused = false;
    // shown by the home screen when on top, after this event (scan_stop() may run in its leave(), during a push);
    // another screen on top (a menu): the home screen's enter shows it when that one is gone
    (void)ui_post(&ev);
}

bool dual_watch_show(void)
{
    if (!dual_watch_is_on()) {
        return false;
    }
    ui_push(&dual_watch_screen, NULL);
    return true;
}

static int16_t path_ref(int i)
{
    int16_t ref = settings.dual_watch_path[i];

    return (ref == 0) ? (int16_t)(-1 - i) : ref;
}

static bool paths_same(void)
{
    return path_ref(0) == path_ref(1);
}

static int selected(void)
{
    return (settings.bitfield_options & BIT_DW_TX_2) ? 1 : 0;
}

static void set_selected(int i)
{
    settings_set_option(BIT_DW_TX_1, i == 0);
    settings_set_option(BIT_DW_TX_2, i == 1);
}

// The home screen's channel or VFO: the selected path (turned on: on top, the other one of the last time below)
static void paths_from_home(void)
{
    int16_t home = (int16_t)channel_details_current_ref();
    int sel = selected();

    if (home == 0) {
        return; // no channel shown
    }
    if (opening) {
        int16_t other;

        opening = false;
        if ((settings.dual_watch_path[0] == 0) && (settings.dual_watch_path[1] == 0)) {
            other = (home == -1) ? -2 : -1; // the first time: a VFO
        } else {
            other = (path_ref(1 - sel) != home) ? path_ref(1 - sel) : path_ref(sel);
        }
        path_zone[1] = path_zone[(other == path_ref(1 - sel)) ? (1 - sel) : sel]; // the other path's own zone
        settings.dual_watch_path[0] = home;
        settings.dual_watch_path[1] = other;
        set_selected(0);
        sel = 0;
        settings_changed();
    } else if (path_ref(sel) != home) {
        settings.dual_watch_path[sel] = home; // changed there (another channel, the VFO, ...)
        settings_changed();
    }
    if (home > 0) {
        path_zone[sel] = settings.current_zone; // the zone it is shown in (another zone picked there too)
    }
}

// The home screen's channel for the radio (its changes made with the keys, the TG picked), NULL: none
static const codeplug_channel_t *home_channel(void)
{
    const ui_screen_t *home = vfo_screen_is_home() ? &vfo_screen : &channel_screen;

    return home->channel ? home->channel() : NULL;
}

static void load_path(int i)
{
    int16_t ref = path_ref(i);
    path_t *p = &paths[i];
    // the selected path, or the same channel or VFO on the other: the home screen's, so both follow what is changed
    const codeplug_channel_t *home = ((i == selected()) || (ref == path_ref(selected()))) ? home_channel() : NULL;
    codeplug_contact_t contact;
    codeplug_rx_group_t group;

    if ((ref > 0) && codeplug_channel_in_use(ref) && (home || codeplug_get_channel(ref, &p->channel))) {
        p->vfo = false;
        if (home) {
            memcpy(&p->channel, home, sizeof(p->channel));
        } else if (kept[i].ref == ref) {
            p->channel.sql = kept[i].sql;
        }
        codeplug_text_name(p->channel.name, CODEPLUG_NAME_LENGTH, p->name, sizeof(p->name));
    } else {
        int n = (ref == -2) ? 1 : 0;

        memcpy(&p->channel, home ? home : vfo_screen_vfo(n), sizeof(p->channel));
        // the VFO's own power (0: the radio's), as the VFO screen
        p->vfo = true;
        snprintf(p->name, sizeof(p->name), "VFO %c", (n == 1) ? 'B' : 'A');
    }
    p->talk_group = 0; // DMR: none, shown and sent as TG 9 (DMR_DEFAULT_TG)
    p->list_only = false;
    if (p->channel.mode == CODEPLUG_MODE_NXDN) {
        p->talk_group = 1; // NXDN: TG 1 when nothing is set (tx_target_apply())
        nxdn_src = nxdn_id_get();
    } else if ((p->channel.mode != CODEPLUG_MODE_DMR) && (p->channel.mode != CODEPLUG_MODE_P25)) {
        return;
    }
    if (home) {
        tx_target_t target;

        tx_target_get(&p->channel, &target);
        if (target.id != 0) {
            p->talk_group = target.id;
        }
        if (target.list_only) {
            p->list_only = true;
            // a codeplug name: fits (24 bytes of UTF-8 at most, codeplug_text_name())
            snprintf(p->list, sizeof(p->list), "%.*s", (int)(sizeof(p->list) - 1), target.name);
        }
    } else {
        bool from_list = false;

        if ((p->channel.rx_group_list != 0) && codeplug_get_rx_group(p->channel.rx_group_list, &group) &&
            (group.contact_count > 0) && codeplug_get_contact(group.contacts[0], &contact)) {
            p->talk_group = contact.id;
            from_list = true;
        }
        if ((p->channel.contact != 0) && codeplug_get_contact(p->channel.contact, &contact)) {
            p->talk_group = contact.id |
                            ((contact.call_type == CODEPLUG_CALL_PRIVATE) ? ((uint32_t)TX_TARGET_PC_FLAG << 24) : 0);
            from_list = false;
        }
        if (from_list && codeplug_channel_rx_only(&p->channel)) {
            p->list_only = true;
            codeplug_text_name(group.name, CODEPLUG_NAME_LENGTH, p->list, sizeof(p->list));
        }
    }
    if ((p->channel.mode == CODEPLUG_MODE_P25) && ((p->talk_group == 0) || (p->talk_group > 0xFFFF))) {
        p->talk_group = 1; // P25: group calls of 16 bits (tx_target_apply())
    }
}

// The paths again; the selected one's squelch kept when it is a channel (load_path())
static void load_paths(void)
{
    int sel = selected();

    load_path(0);
    load_path(1);
    if (!paths[sel].vfo) {
        kept[sel].ref = path_ref(sel);
        kept[sel].sql = paths[sel].channel.sql;
    }
}

// A path's target for the radio: DMR its TX ID, P25 its NAC and talk group (trunk following's too), NXDN its RAN and
// group or unit (16 bits, else TG 1), M17 its CAN, YSF its DG-ID, D-STAR its route; the selected one
// the home screen's, set when its channel is asked (tx_target_apply(): also when the other path is on the radio, so
// it is set again after each event, radio_channel())
static void path_target(int i)
{
    if ((i == selected()) && home_channel()) {
        return; // asking the home screen for its channel gave the radio its target
    }
    if (paths[i].channel.mode == CODEPLUG_MODE_DMR) {
        dmr_set_tx_id(paths[i].talk_group);
    } else if (paths[i].channel.mode == CODEPLUG_MODE_P25) {
        p25_radio_set_target(codeplug_p25_nac(&paths[i].channel), (uint16_t)paths[i].talk_group);
    } else if (paths[i].channel.mode == CODEPLUG_MODE_NXDN) {
        uint32_t id = paths[i].talk_group & CODEPLUG_CONTACT_ID_MAX;
        bool fits = (id != 0) && (id <= 0xFFFF);

        nxdn_radio_set_target(codeplug_nxdn_ran(&paths[i].channel), nxdn_src, fits ? (uint16_t)id : 1,
                              fits && ((paths[i].talk_group >> 24) == TX_TARGET_PC_FLAG));
    } else if (paths[i].channel.mode == CODEPLUG_MODE_M17) {
        m17_radio_set_can(codeplug_m17_can(&paths[i].channel));
    } else if (paths[i].channel.mode == CODEPLUG_MODE_YSF) {
        ysf_radio_set_channel(codeplug_ysf_dgid(&paths[i].channel), codeplug_channel_ysf_vw(&paths[i].channel));
    } else if (paths[i].channel.mode == CODEPLUG_MODE_DSTAR) {
        dstar_radio_set_channel(codeplug_dstar_via_repeater(&paths[i].channel),
                                codeplug_dstar_repeater(&paths[i].channel));
    }
}

// The path the radio is on (radio_channel(), after the event), and its target
static void tune_path(int i, uint32_t now)
{
    current = i;
    state_ms = now;
    tuned_ms = now;
    path_target(i);
}

static bool dmr(void)
{
    return paths[current].channel.mode == CODEPLUG_MODE_DMR;
}

static bool p25(void)
{
    return paths[current].channel.mode == CODEPLUG_MODE_P25;
}

// Something on the path that may become a call: FM a carrier, DMR its sync, P25 a trunk grant followed (gone to the
// voice channel: the call starts with the voice there, p25_radio.c; a control channel alone is no signal)
static bool signal_seen(void)
{
    return p25() ? p25_radio_following() : (dmr() ? dmr_has_sync() : radio_has_carrier());
}

// That something did not become a call (another tone, another colour code, no voice on the voice channel)
static bool check_over(uint32_t elapsed)
{
    return p25() ? !p25_radio_following() : (elapsed >= (dmr() ? DW_CHECK_DMR_MS : DW_CHECK_FM_MS));
}

static uint32_t dwell_ms(void)
{
    return p25() ? DW_DWELL_P25_MS : (dmr() ? DW_DWELL_DMR_MS : DW_DWELL_FM_MS);
}

static bool is_trunk(int i)
{
    return codeplug_channel_p25_trunk(&paths[i].channel);
}

// Its signal shown while the radio is elsewhere: on the air all the time (a control channel, a TETRA cell)
static bool measured(int i)
{
    return is_trunk(i) || (paths[i].channel.mode == CODEPLUG_MODE_TETRA);
}

static bool trunk_measured(int i)
{
    return measured(i) && (trunk[i].freq != 0) && (trunk[i].freq == paths[i].channel.rx_freq);
}

// The CC tag on a trunking path's card: its control channel heard lately
static bool trunk_cc(int i, uint32_t now)
{
    return trunk_measured(i) && (trunk[i].cc_ms != 0) && ((now - trunk[i].cc_ms) < DW_CC_SHOWN_MS);
}

static int8_t s_level(int dbm)
{
    s_meter_data_t meter;

    s_meter_set_signal(&meter, dbm);
    return (int8_t)(meter.s_units + (meter.over_s9 / 10));
}

// The path on the radio, a P25 trunking or TETRA one: its signal measured (after the retune settled), a trunking
// one's control channel too; true: what its card shows of them changed (either path: a CC tag goes out by itself)
static bool trunk_watch(uint32_t now, uint32_t elapsed)
{
    bool changed = false;

    if (measured(current) && (elapsed >= DW_SETTLE_MS)) {
        if (trunk[current].freq != paths[current].channel.rx_freq) {
            trunk[current].freq = paths[current].channel.rx_freq;
            trunk[current].cc_ms = 0;
        }
        if (is_trunk(current) && p25_radio_control_heard()) {
            trunk[current].cc_ms = (now != 0) ? now : 1; // 0: not heard (not now | 1: after now)
        }
        trunk[current].dbm = (int16_t)frame_signal_dbm();
    }
    for (int i = 0; i < 2; i++) {
        bool cc = trunk_cc(i, now);
        int8_t s = trunk_measured(i) ? s_level(trunk[i].dbm) : -1;

        if ((cc != trunk[i].cc_drawn) || (s != trunk[i].s_drawn)) {
            trunk[i].cc_drawn = cc;
            trunk[i].s_drawn = s;
            changed = true;
        }
    }
    return changed;
}

// Every DW_TICK_MS (uiDualWatch.c watch()); true: redraw
static bool watch(uint32_t now)
{
    uint32_t elapsed = now - state_ms;
    state_t was = state;
    bool trunk_changed = trunk_watch(now, elapsed);

    // An APRS beacon asks for the selected path (#686): there and staying, as after the PTT (the hang once let go)
    if (radio_dual_watch_holding()) {
        if (current != selected()) {
            tune_path(selected(), now);
        }
        state = STATE_HANG;
        signal_ms = now;
    }
    switch (state) {
        case STATE_WATCHING:
            if (elapsed < DW_SETTLE_MS) {
                break;
            }
            if (radio_audio_heard()) {
                state = STATE_RECEIVING;
                signal_ms = now;
            } else if (signal_seen()) {
                state = STATE_CHECKING;
                state_ms = now;
            } else if ((elapsed >= dwell_ms()) && !paths_same()) {
                tune_path(1 - current, now);
            }
            break;
        case STATE_CHECKING:
            if (radio_audio_heard()) {
                state = STATE_RECEIVING;
                signal_ms = now;
            } else if (check_over(elapsed)) {
                state = STATE_WATCHING; // nothing for us: go on
                if (!paths_same()) {
                    tune_path(1 - current, now);
                }
            }
            break;
        case STATE_RECEIVING:
        case STATE_HANG:
            if (radio_audio_heard()) {
                state = STATE_RECEIVING;
                signal_ms = now;
            } else {
                if (state == STATE_RECEIVING) {
                    state = STATE_HANG;
                }
                if ((now - signal_ms) >= DW_HANG_MS) {
                    state = STATE_WATCHING;
                    state_ms = now;
                }
            }
            break;
    }
    radio_set_dual_watch_held((state == STATE_RECEIVING) || (state == STATE_HANG)); // the APRS receiver there
    radio_set_dual_watch_on_selected((current == selected()) && ((now - tuned_ms) >= DW_SETTLE_MS)); // a beacon's
    if ((state != was) || trunk_changed || ((state == STATE_RECEIVING) && ((now - redraw_ms) >= DW_REDRAW_RX_MS))) {
        redraw_ms = now;
        return true;
    }
    return false;
}

// The channel of the screen (ui_screen_t.channel): the path watched
static const codeplug_channel_t *radio_channel(void)
{
    path_target(current);
    return &paths[current].channel;
}

static void enter(void *arg)
{
    uint32_t now = systime_get_ms();
    bool from_tx = transmitted; // back from the transmission (uiDualWatchPrepareTx())

    (void)arg;
    transmitted = false;
    sk2_held = false;
    paths_from_home();
    load_paths();
    if (from_tx) {
        tune_path(current, now);
        signal_ms = now;
    } else {
        tune_path(selected(), now);
        state = STATE_WATCHING;
    }
    radio_set_dual_watch(true);
    radio_set_scanning(true); // no receive beeps at each path
    ui_timer_start(DW_TICK_MS);
}

static void leave(void)
{
    radio_set_dual_watch_held(false);
    radio_set_dual_watch_on_selected(false);
    radio_set_dual_watch(false);
    radio_set_scanning(false);
}

// Back on top after the home screen took a key: the selected path as it is there now; changed (another channel, a
// frequency, ...): listened to at once
static void resume(void)
{
    codeplug_channel_t before;
    int sel = selected();
    int16_t ref = path_ref(sel);

    memcpy(&before, &paths[sel].channel, sizeof(before));
    paths_from_home();
    load_paths();
    if ((path_ref(sel) != ref) || (memcmp(&before, &paths[sel].channel, sizeof(before)) != 0)) {
        tune_path(sel, systime_get_ms());
        state = STATE_WATCHING;
    } else if (current == sel) {
        (void)home_channel(); // its target again
    }
    radio_set_dual_watch(true);
    radio_set_scanning(true);
    ui_timer_start(DW_TICK_MS);
}

// Kept on top after the home screen took a key: not when it started a scan (paused until it stops: the scan is theirs)
static bool keep(void)
{
    if ((channel_screen_scanning() || vfo_screen_scanning()) && dual_watch_is_on()) {
        scan_paused = true;
    }
    return dual_watch_is_on();
}

// The home screen on the selected path (done under this screen)
static bool go_to_selected(void *arg)
{
    int16_t ref = path_ref(selected());

    (void)arg;
    if (ref < 0) {
        int n = -1 - ref;

        if (vfo_screen_current() != n) {
            settings.current_vfo_number = (uint8_t)n;
            settings_changed();
        }
        if (!vfo_screen_is_home()) {
            vfo_screen_show();
        }
    } else if (channel_screen_select(ref, path_zone[selected()]) && vfo_screen_is_home()) {
        vfo_screen_leave();
    }
    return true;
}

static void select_path(int i)
{
    if (i == selected()) {
        return;
    }
    set_selected(i);
    settings_changed();
    if (state == STATE_HANG) {
        state = STATE_WATCHING; // the hang after the other path's signal or our transmission ended
    }
    if (ui_under(go_to_selected, NULL, keep)) {
        if ((path_ref(i) > 0) && (kept[i].ref == path_ref(i)) && !vfo_screen_is_home()) {
            channel_screen_set_squelch(kept[i].sql); // the home screen on that channel again, with its squelch
        }
        resume();
    }
}

// The PTT: on the selected path, then stay on it for the answer
static void transmit(void)
{
    uint32_t now = systime_get_ms();
    int p = selected();

    if (p != current) {
        tune_path(p, now);
    }
    state = STATE_HANG;
    signal_ms = now;
    transmitted = true;
    tx_screen_open(text(TEXT_DUAL_WATCH), paths[p].name, &paths[p].channel);
}

static bool handle(const ui_event_t *ev)
{
    switch (ev->type) {
        case UI_EVENT_TIMER: {
            bool redraw = watch(systime_get_ms());

            ui_timer_start(DW_TICK_MS);
            return redraw;
        }
        case UI_EVENT_DATA:
            // The auto lock is the home screen's, as the lock key is (#458): only that bit goes down to it
            if (ev->what & UI_DATA_AUTOLOCK) {
                ui_event_t lock = {.type = UI_EVENT_DATA, .what = UI_DATA_AUTOLOCK};

                if (!ui_handle_under(&lock, keep)) {
                    return false; // the lock PIN's lock screen on top
                }
                resume(); // the paths read again there
                return true;
            }
            load_paths();
            return true;
        case UI_EVENT_ROTARY:
        case UI_EVENT_KEY_PRESS:
        case UI_EVENT_KEY_LONG:
        case UI_EVENT_KEY_REPEAT:
        case UI_EVENT_KEY_RELEASE:
            break;
        default:
            return false;
    }

    if ((ev->type != UI_EVENT_ROTARY) && (ev->key == UI_KEY_PTT)) {
        if ((ev->type == UI_EVENT_KEY_PRESS) && !lock_screen_filter(ev)) {
            transmit();
        }
        return false;
    }
    // The dual watch key (KEYMAP_DUAL_WATCH, SK2 + the right key unless set otherwise): off, back to the home screen
    // on the selected path. The keymap sees the key (a side key then was combined: not its own action on release);
    // the rest of the key goes to the home screen, which takes no release without its press
    if ((ev->type != UI_EVENT_ROTARY) &&
        (keymap_action(ev, vfo_screen_is_home() ? KEYMAP_SCREEN_VFO : KEYMAP_SCREEN_CHANNEL) == KEYMAP_DUAL_WATCH)) {
        if (!lock_screen_filter(ev)) {
            dual_watch_set(false);
            ui_pop();
        }
        return false;
    }
    if ((ev->type != UI_EVENT_ROTARY) && (ev->key == UI_KEY_SK2) &&
        ((ev->type == UI_EVENT_KEY_PRESS) || (ev->type == UI_EVENT_KEY_RELEASE))) {
        sk2_held = (ev->type == UI_EVENT_KEY_PRESS); // and the key goes on to the home screen
    }
    // UP / DOWN alone: the upper / lower path selected (its press; the rest of the key is ours too)
    if ((ev->type != UI_EVENT_ROTARY) && ((ev->key == UI_KEY_UP) || (ev->key == UI_KEY_DOWN)) &&
        !(ev->modifiers & (UI_MODIFIER_SK1 | UI_MODIFIER_SK2)) && (channel_screen_typed() == 0)) {
        if ((ev->type == UI_EVENT_KEY_PRESS) && !lock_screen_filter(ev)) {
            select_path((ev->key == UI_KEY_UP) ? 0 : 1);
            return true;
        }
        return false;
    }
    // Any other key: the home screen's, on the selected path
    if (ui_handle_under(ev, keep)) {
        resume();
        return true;
    }
    return false;
}

// The tones, short (#220): "CT 88.5" the same both ways, else "T 88.5", "R 100.0" or both; DCS "D023N"
static void tone_text(const codeplug_channel_t *ch, char *out, size_t size)
{
    char rx[12];
    char tx[12];

    tones_format(ch->rx_tone, rx, sizeof(rx));
    tones_format(ch->tx_tone, tx, sizeof(tx));
    rx[strcspn(rx, "H")] = '\0'; // "88.5Hz": the Hz dropped
    tx[strcspn(tx, "H")] = '\0';
    if ((ch->rx_tone == ch->tx_tone) && (ch->rx_tone != CODEPLUG_CSS_NONE)) {
        snprintf(out, size, "%s%s", (ch->rx_tone & TONES_DCS) ? "" : "CT ", rx);
    } else if ((ch->rx_tone != CODEPLUG_CSS_NONE) && (ch->tx_tone != CODEPLUG_CSS_NONE)) {
        snprintf(out, size, "T %s  R %s", tx, rx);
    } else if (ch->tx_tone != CODEPLUG_CSS_NONE) {
        snprintf(out, size, "T %s", tx);
    } else if (ch->rx_tone != CODEPLUG_CSS_NONE) {
        snprintf(out, size, "R %s", rx);
    } else {
        out[0] = '\0';
    }
}

// A caller not looked up in the ID list: the callsign of its private contact (*id the ID, shown too), else the ID
static bool contact_caller(uint32_t number, char *who, size_t size, uint32_t *id)
{
    if (dmr_ids_contact_name(number, who, size) && (who[0] != '\0')) {
        who[strcspn(who, " ")] = '\0';
        *id = number;
    } else {
        snprintf(who, size, "%lu", (unsigned long)number);
    }
    return true;
}

// A talk group's name: its group call contact's, else "" (as the call panel's)
static void group_name(uint32_t tg, char *out, size_t size)
{
    codeplug_contact_t contact;
    int index = codeplug_contact_find(tg, CODEPLUG_CALL_GROUP, 0);

    out[0] = '\0';
    if ((index > 0) && codeplug_get_contact(index, &contact)) {
        codeplug_text_name(contact.name, CODEPLUG_NAME_LENGTH, out, size);
    }
}

// Who is calling on a path being received, for its panel: the callsign of an ID found in the ID list (*id the ID, shown
// too), or the ID itself (*id 0); a callsign mode's callsign (M17, YSF, D-STAR); FM's MDC1200 unit ID; a P25 call with
// no identity: Unknown.
// false: not known yet (DMR before its LC, P25 before its LDU1, a late entry ...)
static bool path_caller(const codeplug_channel_t *ch, char *who, size_t size, uint32_t *id)
{
    dmr_call_t dmr;
    p25_call_t p25;
    nxdn_call_t nxdn;
    m17_call_t m17;
    ysf_call_t ysf;
    dstar_call_t dstar;
    mdc_rx_call_t mdc;
    mdc_rx_dtmf_t dtmf;
    uint32_t number;

    *id = 0;
    switch (ch->mode) {
        case CODEPLUG_MODE_DMR:
            if (!frame_dmr_call(&dmr)) {
                return false;
            }
            number = dmr.source;
            break;
        case CODEPLUG_MODE_P25:
            if (!frame_p25_call(&p25) || !p25.src_known) {
                return false;
            }
            if ((p25.src == 0) || (p25.src == P25_UNIT_ALL)) {
                snprintf(who, size, "%s", text(TEXT_UNKNOWN)); // as the call panel (#324)
                return true;
            }
            number = p25.src;
            if (!dmr_ids_lookup_for(CODEPLUG_MODE_P25)) { // not in the ID list (#126): a contact, else the ID
                return contact_caller(number, who, size, id);
            }
            break;
        case CODEPLUG_MODE_NXDN: // its own IDs: the database's NXDN IDs (#401)
            if (!frame_nxdn_call(&nxdn) || (nxdn.src == 0)) {
                return false;
            }
            number = nxdn.src;
            break;
        case CODEPLUG_MODE_M17:
            if (!frame_m17_call(&m17) || (m17.src[0] == '\0')) {
                return false;
            }
            snprintf(who, size, "%s", m17.src);
            return true;
        case CODEPLUG_MODE_YSF:
            if (!frame_ysf_call(&ysf) || (ysf.src[0] == '\0')) {
                return false;
            }
            snprintf(who, size, "%s", ysf.src);
            return true;
        case CODEPLUG_MODE_DSTAR:
            if (!frame_dstar_call(&dstar) || (dstar.my1[0] == '\0')) {
                return false;
            }
            snprintf(who, size, "%s", dstar.my1);
            return true;
        case CODEPLUG_MODE_FM: // an MDC1200 caller: its contact's name, else the 4 hex digits (as the call panel, #472);
                               // else DTMF received: its symbols
            if (frame_mdc_call(&mdc)) {
                mdc_rx_caller_text(mdc.unit_id, who, (int)size);
                return true;
            }
            if (frame_dtmf(&dtmf)) {
                snprintf(who, size, "DTMF %s", dtmf.symbols);
                return true;
            }
            return false;
        default:
            return false;
    }
    dmr_ids_caller_text(dmr_ids_key(ch->mode, number), who, size); // "callsign name": the callsign only
    who[strcspn(who, " ")] = '\0';
    if (who[0] != '\0') {
        *id = number;
    } else {
        snprintf(who, size, "%lu", (unsigned long)number);
    }
    return true;
}

// A P25 path's detail line: on a trunking path HOLD (a talk group held) or CC (its control channel heard), then the
// talk group: of the call heard (its contact's name, else its number), else the one transmitted to; receive only
// on its TG list alone: TG None and the list's name (#459)
static void p25_detail(int i, bool receiving, char *out, size_t size)
{
    const char *tag = "";
    char group[LAST_HEARD_TEXT_SIZE];
    uint32_t tg = paths[i].talk_group & 0xFFFF;
    p25_call_t call;

    if (is_trunk(i)) {
        tag = (p25_radio_held_group() != 0) ? "HOLD  " : (trunk_cc(i, systime_get_ms()) ? "CC  " : "");
    }
    if (receiving && frame_p25_call(&call)) {
        if (call.lco == P25_LCO_UNIT) {
            snprintf(out, size, "%s%s %lu", tag, text(TEXT_PC), (unsigned long)(call.dst & 0xFFFFFF));
            return;
        }
        tg = call.tgid;
    } else if (paths[i].list_only) { // receive only, its TG list followed with no TG of its own: TG None, the list
        snprintf(out, size, "%s%s %s  %s", tag, text(TEXT_TG), text(TEXT_NONE), paths[i].list);
        return;
    }
    group_name(tg, group, sizeof(group));
    if (group[0] != '\0') {
        snprintf(out, size, "%s%s", tag, group);
    } else {
        snprintf(out, size, "%s%s %lu", tag, text(TEXT_TG), (unsigned long)tg);
    }
}

static void draw_panel(int i, int tx)
{
    const path_t *p = &paths[i];
    const codeplug_channel_t *ch = &p->channel;
    int32_t top = CARD_TOP + (i * CARD_STEP);
    int32_t x = IN_X;
    int32_t lx = x;
    bool receiving = ((i == current) || paths_same()) && ((state == STATE_RECEIVING) || (state == STATE_HANG));
    bool ptt = (i == tx);
    bool typing = (i == selected()) && !vfo_screen_is_home() && (channel_screen_typed() > 0);
    int32_t right = IN_RIGHT;
    int power = (ch->libre_dmr_power != 0) ? (ch->libre_dmr_power - 1) : settings.tx_power_level;
    char buffer[48];
    char detail[48]; // "HOLD  TG None  " and a TG list's name (p25_detail())
    static const font_t *const name_fonts[] = {&font_roboto32_bold, &font_roboto24_bold};
    layout_row_t rows[ROWS];

    if (!fb_window_rows(top, top + CARD_H)) {
        return;
    }
    for (int r = 0; r < ROWS; r++) {
        rows[r].height = row_heights[r];
        rows[r].removed = false;
    }
    // A channel with the frequencies hidden (display options): their room to the name; a VFO keeps them
    rows[ROW_FREQ].removed =
        !p->vfo && (extra_option(EXTRA_OPTION_HIDE_FREQUENCY) || extra_option(EXTRA_OPTION_HIDE_FREQUENCY_DW));
    int32_t name_height = layout_column(rows, ROWS, ROW_NAME, top + ROWS_TOP);

    // The card: the selected path's framed in the accent colour, the other plain; the receiving path's lit (the receive
    // colour's frame, its face tinted: seen at a glance), the other then faded
    bool other_receiving = !receiving && ((state == STATE_RECEIVING) || (state == STATE_HANG));

    if (receiving) {
        card_draw_framed(top, top + CARD_H, CARD_RADIUS, theme_colour(THEME_COLOUR_RX), CARD_LIT_TINT, false);
    } else if (other_receiving) {
        card_draw_faded(top, top + CARD_H, CARD_RADIUS, false, 0);
    } else if (i == selected()) {
        card_draw_framed(top, top + CARD_H, CARD_RADIUS, theme_colour(THEME_COLOUR_ACCENT), 0, false);
    } else {
        card_draw(top, top + CARD_H, CARD_RADIUS, false, 0);
    }

    // A call heard on this path: who is talking takes the large line, the path's name goes to the header
    char who[LAST_HEARD_TEXT_SIZE];
    uint32_t caller_id = 0;
    bool caller = receiving && path_caller(ch, who, sizeof(who), &caller_id);
    bool known = (caller_id != 0); // an ID with its callsign: the callsign large, the ID top right

    // The header: CH n or VFO (a call: the path's name); on the far right the transmit path's tag, white on the
    // transmit colour, its place kept on both paths (nothing moves when the transmit path or the right side changes);
    // before it the power and the mode's box (a known caller: the ID instead)
    const int32_t header_y = rows[ROW_HEADER].y;
    const int32_t text_y = header_y - 1; // roboto17: 21 rows on the 20 of the header
    const font_t *small = &font_roboto17;
    if (layout_row_drawn(&rows[ROW_HEADER], 0)) {
        const int32_t tag_w = tag_width(ICONS_TX, NULL, &font_roboto14);

        right -= tag_w;
        if (ptt) { // the transmit icon on a tag of the transmit colour (card.c)
            (void)tag_draw(right, header_y - 1, PILL_HEIGHT + 2, ICONS_TX, NULL, &font_roboto14, THEME_COLOUR_TX);
        }
        right -= 6;
        if (known) {
            snprintf(buffer, sizeof(buffer), "ID %lu", (unsigned long)caller_id);
            right -= font_text_width(small, buffer);
            draw_text(right, text_y, buffer, small, FONT_ALIGN_LEFT, THEME_COLOUR_TEXT_LABEL);
        } else {
            right -= font_text_width(small, bars_power_label((power < 10) ? power : 9));
            draw_text(right, text_y, bars_power_label((power < 10) ? power : 9), small, FONT_ALIGN_LEFT,
                      THEME_COLOUR_TEXT_LABEL);
            // the mode on its box, as the bottom bar's (card.c)
            right -= mode_box_width(&font_roboto14) + 8;
            (void)mode_box_draw(right, header_y, PILL_HEIGHT, codeplug_mode_name(ch->mode), &font_roboto14);
        }

        // On the left, in what the right side left: CH n or VFO in the text colour (a call: the path's name)
        if (caller) {
            snprintf(buffer, sizeof(buffer), "%s", p->name);
        } else if (p->vfo) {
            snprintf(buffer, sizeof(buffer), "VFO");
        } else {
            snprintf(buffer, sizeof(buffer), "CH %d", path_ref(i));
        }
        draw_text_fitted(x, text_y, buffer, small, right - 6 - x, THEME_COLOUR_TEXT);
    }

    // The name, large; a call: the caller's callsign (its ID when not known); typed on the selected path: the channel
    // number or the frequency. The path not selected and quiet: its name in the label colour
    theme_colour_t name_colour =
        other_receiving ? THEME_COLOUR_TEXT_DIM
                        : ((receiving || (i == selected())) ? THEME_COLOUR_TEXT : THEME_COLOUR_TEXT_LABEL);

    // the name's row grown by the hidden frequencies' room (name_height): a strip over any of it draws the name (#439)
    if (layout_row_drawn(&rows[ROW_NAME], name_height - rows[ROW_NAME].height)) {
        if ((i == selected()) && vfo_screen_is_home() && vfo_screen_draw_entry(x, rows[ROW_NAME].y, &font_roboto24_bold)) {
            // the frequency being typed
        } else if (typing) {
            snprintf(buffer, sizeof(buffer), "-> %d", channel_screen_typed());
            draw_text(x, rows[ROW_NAME].y, buffer, &font_roboto24_bold, FONT_ALIGN_LEFT, THEME_COLOUR_TEXT);
        } else {
            layout_text((caller ? who : p->name), name_fonts, 2, x, rows[ROW_NAME].y, IN_RIGHT - x, name_height,
                        name_colour);
        }
    }

    // The receive and the transmit frequencies on one line in the dual watch's style (freq_text.h: Saira 17), no "RX" /
    // "TX" (no room): the receive one in the text colour, the transmit one in its colour; the
    // selected VFO: in the one the knob and the digits change, the digits its step changes marked (^) (SK2 + UP / DOWN
    // choose it)
    bool edited_vfo = (i == selected()) && p->vfo && vfo_screen_is_home();
    const freq_style_t *style = &FREQ_STYLE_DUAL_WATCH;
    const int32_t freq_y = rows[ROW_FREQ].y + font_roboto17.ascent - style->large->ascent; // on the old baseline

    lx = x;
    for (int f = 0; (f < 2) && layout_row_drawn(&rows[ROW_FREQ], 6); f++) { // the step marks under it
        uint32_t frequency = f ? ch->tx_freq : ch->rx_freq;
        int32_t start = lx;

        snprintf(buffer, sizeof(buffer), "%lu.%05lu", (unsigned long)(frequency / 100000),
                 (unsigned long)(frequency % 100000));
        lx = freq_text_draw(lx, freq_y, buffer, style, (f ? THEME_COLOUR_TX : THEME_COLOUR_TEXT));
        if (edited_vfo && ((f == 1) == vfo_screen_editing_tx())) {
            vfo_screen_draw_step_marks(start, freq_y, buffer, style, vfo_screen_step(), f == 1, 4);
        }
        lx += 12;
    }

    // The detail line: the timeslot and TG or the tones, and on the right the squelch of the analog modes (#175): its
    // icon and the value
    int32_t detail_end = IN_RIGHT;

    if (layout_row_drawn(&rows[ROW_DETAIL], 0)) {
        if (codeplug_mode_is_analog(ch->mode)) {
            int sql = (ch->sql != 0) ? ch->sql : settings.squelch_defaults[radio_band_of(ch->rx_freq)];
            int32_t baseline = rows[ROW_DETAIL].y + font_roboto17.ascent;

            // the monitored path (#313): the speaker and "Monitor" in the warning colour instead
            bool monitor = radio_monitoring_channel(ch);
            theme_colour_t colour = monitor ? THEME_COLOUR_WARNING : THEME_COLOUR_TEXT_LABEL;

            if (monitor) {
                snprintf(buffer, sizeof(buffer), "%s", text(TEXT_KEY_MONITOR));
            } else {
                snprintf(buffer, sizeof(buffer), "%d%%", (sql - SQUELCH_MIN) * SQUELCH_PERCENT_STEP);
            }
            detail_end -= font_text_width(&font_roboto17, buffer);
            draw_text(IN_RIGHT, rows[ROW_DETAIL].y, buffer, &font_roboto17, FONT_ALIGN_RIGHT, colour);
            detail_end -= 4 + (monitor ? ICONS_WIDTH : ICONS_SQUELCH_WIDTH);
            icons_draw(detail_end, baseline - 15, (monitor ? ICONS_SOUND : ICONS_SQUELCH), colour); // bars end on row 14
            detail_end -= 8;
        }
        if ((ch->mode == CODEPLUG_MODE_DMR) && p->list_only) { // receive only on its TG list: the list's name
            snprintf(detail, sizeof(detail), "TS%d  CC%u  %s", ((ch->flag2 & 0x40) ? 2 : 1),
                     (unsigned)codeplug_colour_code(ch), p->list);
        } else if (ch->mode == CODEPLUG_MODE_DMR) {
            // the timeslot, the colour code, the TG (no squelch on DMR: the line's room is theirs)
            snprintf(detail, sizeof(detail), "TS%d  CC%u  %s %lu", ((ch->flag2 & 0x40) ? 2 : 1),
                     (unsigned)codeplug_colour_code(ch),
                     ((p->talk_group >> 24) == TX_TARGET_PC_FLAG) ? "PC" : "TG", // a private call (## on DMR, #344)
                     (unsigned long)((p->talk_group & CODEPLUG_CONTACT_ID_MAX) ? (p->talk_group & CODEPLUG_CONTACT_ID_MAX)
                                                                                : DMR_DEFAULT_TG));
        } else if (ch->mode == CODEPLUG_MODE_P25) {
            p25_detail(i, receiving, detail, sizeof(detail));
        } else {
            tone_text(ch, detail, sizeof(detail));
        }
        if (detail[0] != '\0') { // cut short before the squelch (only the longest tones: two DCS codes)
            draw_text_fitted(x, rows[ROW_DETAIL].y, detail, &font_roboto17, detail_end - x, THEME_COLOUR_TEXT_LABEL);
        }
    }

    // The S meter's bar: the signal while receiving; a trunking path's control channel (#459) or a TETRA cell (#721)
    // as last measured; else unlit (its place kept: nothing moves)
    s_meter_data_t meter = {.active = true, .open = receiving && frame_receiving()};

    s_meter_set_signal(&meter, receiving ? frame_signal_dbm() : (trunk_measured(i) ? trunk[i].dbm : -200));
    s_meter_draw_bar(x, top + METER_Y, IN_RIGHT - x, METER_H, &meter);
}

static void draw(void)
{
    bars_status_t status = {0};
    bool typing = vfo_screen_is_home() ? vfo_screen_typing() : (channel_screen_typed() > 0);

    status.state = frame_receiving() ? BARS_RECEIVING : BARS_IDLE;
    bars_draw_status(&status);
    draw_panel(0, selected());
    draw_panel(1, selected());
    if (typing) {
        bars_draw_keys(text(TEXT_UI_OK), text(TEXT_UI_DELETE)); // as on the home screens
    } else {
        // The right key: where it goes (the selected path to the VFO or back to its channel); SK2 held, when SK2 +
        // the right key is the dual watch key: Close
        keymap_binding_t close = keymap_binding(KEYMAP_DUAL_WATCH);
        bool closes = sk2_held && (close.key == UI_KEY_RED) && (close.modifiers == UI_MODIFIER_SK2) && !close.long_press;
        const char *right = closes ? text(TEXT_UI_CLOSE) : (vfo_screen_is_home() ? text(TEXT_APRS_CHANNEL) : "VFO");

        bars_draw_keys(text(TEXT_MENU), right);
    }
}

const ui_screen_t dual_watch_screen = {
    .enter = enter,
    .leave = leave,
    .handle = handle,
    .draw = draw,
    .channel = radio_channel,
};

void dual_watch_info(dual_watch_info_t *info)
{
    static const char *const STATES[] = {"watching", "checking", "receiving", "hang"};

    info->on = dual_watch_is_on();
    info->path[0] = path_ref(0);
    info->path[1] = path_ref(1);
    info->selected = selected();
    info->current = current;
    info->tx = selected();
    info->state = STATES[state];
}

void dual_watch_paths_changed(void)
{
    if (dual_watch_is_on()) {
        load_paths();
    }
}
