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
 * OpenDMR, screen: the VFO screen of the main firmware (uiVFOMode.c drawVfoScreen() and handleEvent(),
 * docs/ui-design.md 5.2): "VFO A", the frequency the keys change (RX or TX) and the step; that frequency large (being
 * entered: the next digit underlined); the other frequency (RX changed moves TX along, the offset kept; TX changed
 * alone); the tone or the contact; the S meter (compact); the bottom bar. The VFO shown is the one the radio receives
 * (radio.c); the PTT transmits (tx_screen.c).
 *
 * Keys (as the main firmware on the DM-32):
 *   UP / DOWN, rotary   the chosen frequency one step up / down (held: repeat); SK2 + UP / DOWN (keymap.c) chooses
 *                       the RX (upper) or the TX (lower) one: in white, its step digit underlined, the one digits enter
 *   0 - 9               frequency entry (8 digits, xxx.xxxxx MHz; not 0 first); then the left key or the 8th digit
 *                       sets it, LEFT deletes a digit, the right key cancels
 *   SK1 + SK2 held      shows the frequencies swapped (reverse repeater)
 *   left key            menu; held: VFO quick menu; SK2 + left key: channel details of the VFO
 *   right key           channel screen; held: the other VFO
 *   the shortcuts of keymap.c (SK2 + UP / DOWN the frequency changed, * timeslot or bandwidth, SK1 + * FM / DMR,
 *   LEFT / RIGHT TG or squelch, SK2 + LEFT / RIGHT power, # number entry ...)
 * The VFO goes to the radio with the timeslot and TG of tx_target.c. The screen doesn't tune the radio: it gives the VFO
 * (radio_channel()) when the UI task asks, after each event (ui_tune()), also while the menus are over it.
 * Scan (keymap.c, SK1 + UP; scan.c, uiVFOMode.c scanning()): the RX frequency in VFO steps from the VFO's low to high
 * scan limit (settings, the quick menu sets them), round again; without limits the band of the frequency. Shown on
 * the TX line while it scans; * on a paused frequency skips it for this scan.
 * The left and right keys act on their release, and only when their press came to this screen (a list that was left
 * with the press of a key doesn't open the menu here with its release).
 *
 * The VFOs are channels of the codeplug (codeplug_write.c), kept in RAM (vfo_screen_vfo()). Changes on this screen
 * are written at power off, the one place they are written (vfo_power_off_save()); the channel details and the quick
 * menu write a VFO at once (vfo_screen_save()).
 */

#include <stdio.h>
#include <string.h>
#include "widgets.h"
#include "draw.h"
#include "fonts.h"
#include "icons.h"
#include "text.h"
#include "settings.h"
#include "codeplug.h"
#include "codeplug_text.h"
#include "battery.h"
#include "datetime.h"
#include "list_screen.h"
#include "tones.h"
#include "menus.h"
#include "channel_screen.h"
#include "lockouts.h"
#include "channel_details.h"
#include "channel_grid.h"
#include "vfo_screen.h"
#include "ident_screen.h"
#include "power.h"
#include "lock_screen.h"
#include "radio.h"
#include "tx_screen.h"
#include "sound.h"
#include "util.h"
#include "dmr.h"
#include "frame_values.h"
#include "qso_panel.h"
#include "cli.h"
#include "keymap.h"
#include "quick_keys.h"
#include "tx_target.h"
#include "ysf_hash.h"
#include "number_entry.h"
#include "freq_entry.h"
#include "fm_radio.h"
#include "scan.h"
#include "scan_view.h"
#include "dual_watch.h"
#include "contacts.h"
#include "aprs.h"
#include "options.h"
#include "extra_options.h"
#include "group_pick.h"
#include "dstar_your.h"
#include "dstar_radio.h"

#define FREQ_DIGITS     8 // xxx.xxxxx MHz: the frequency in 10 Hz
#define FREQ_DOT_AFTER  3
#define POWER_LEVEL_MAX 8 // 10 W; 9 is the user power ("+W-")
#define POWER_USER      9
#define SQUELCH_MIN     1 // codeplug sql: 0 the band default, 1 .. 21: 0 .. 100 %
#define SQUELCH_MAX     21
#define SQUELCH_PERCENT_STEP 5

#define FLAG2_TIMESLOT_2       0x40
#define FLAG4_BANDWIDTH_25K    0x02
#define VFO_STEP_SHIFT         4

// Layout of drawVfoScreen(), LCD pixels
#define RX_CARD_Y      60 // the receive and the transmit frequencies, a card each (widgets.h)
#define TX_CARD_Y      122
#define FREQ_CARD_H    56
#define FREQ_IN_X      (WIDGET_SAFE + CARD_EDGE + 8) // the text in a card, after its colour edge
#define FREQ_BASELINE  47 // the large digits' baseline in a card (freq_text.h): their ink rows 19 - 46, the marks under
#define STEP_MARK_ROWS 5
#define TONE_Y         192 // the chips: DMR the TG; FM the tone and the squelch
#define S_METER_Y   250

// The same index means another step in USB and LSB: theirs start at 100 Hz, to tune a voice in (#471). 8.33 kHz last
// (#636, the stored indexes kept); USB and LSB have no 9th
static const uint16_t steps[VFO_SCREEN_STEPS] = {250, 500, 625, 1000, 1250, 2500, 3000, 5000, RADIO_STEP_8K33};
static const uint16_t ssb_steps[VFO_SCREEN_STEPS - 1] = {10, 50, 100, 250, 500, 625, 900, 1000};

unsigned vfo_screen_step_count(const codeplug_channel_t *v)
{
    return codeplug_mode_is_ssb(v->mode) ? (VFO_SCREEN_STEPS - 1) : VFO_SCREEN_STEPS;
}

unsigned vfo_screen_step_of(const codeplug_channel_t *v)
{
    unsigned index = (v->vfo_flag5 >> VFO_STEP_SHIFT) % VFO_SCREEN_STEPS;

    if (codeplug_mode_is_ssb(v->mode)) {
        return ssb_steps[(index < (VFO_SCREEN_STEPS - 1)) ? index : (VFO_SCREEN_STEPS - 2)];
    }
    return steps[index];
}

uint32_t vfo_screen_step_frequency(const codeplug_channel_t *v, uint32_t frequency, int steps_count)
{
    unsigned step = vfo_screen_step_of(v);

    if (step != RADIO_STEP_8K33) {
        return (uint32_t)((int32_t)frequency + (steps_count * (int32_t)step));
    }
    int32_t number = (int32_t)radio_8k33_number(frequency);
    uint32_t nearest = radio_8k33_frequency((uint32_t)number);

    if (((steps_count > 0) && (nearest > frequency)) || ((steps_count < 0) && (nearest < frequency))) {
        steps_count -= (steps_count > 0) ? 1 : -1; // off the channels: the nearest that way is the first step
    }
    number += steps_count;
    return (number < 0) ? 0 : radio_8k33_frequency((uint32_t)number);
}

void vfo_screen_step_mode_changed(codeplug_channel_t *v, uint8_t old_mode)
{
    if (codeplug_mode_is_ssb(v->mode) != codeplug_mode_is_ssb(old_mode)) {
        v->vfo_flag5 &= (uint8_t)~(0x0F << VFO_STEP_SHIFT); // the first step of the other list
    }
}

// The bands of the radio (codeplug_frequency_is_valid()), to go from the end of one to the next with the knob
static const uint32_t band_edges[][2] = {
    {1600000, 13699750},  {13700000, 18000000}, {18000250, 19999750},
    {20000000, 27997500}, {28000000, 52000000}, {52000250, 62800000}};

static codeplug_channel_t vfos[2];  // 2 x 64 bytes
static codeplug_channel_t radio_ch; // the channel for the radio: the VFO with its TG (tx_target_apply())
static tx_target_t target;          // its TG (DMR)
static bool loaded[2];
static bool home_is_vfo = false;
static bool dirty[2]; // a VFO changed here, for the power off

static bool editing_tx = false; // the TX frequency was stepped last: shown large, digits enter it

static scan_t scan = {.swallow_key = UI_KEY_COUNT, .threshold = true}; // the scan page's threshold (UP / DOWN)
static scan_view_t scan_page; // what the scan page shows (scan_view.h)
static bool sweeping;             // the scan's radio sweep runs (scan_sweep()); else it checks a signal it found
static codeplug_channel_t sweep_ch; // the VFO as the sweep receives: FM, receive only, no tones, narrow
static bool scan_stops;    // a signal stops the scan (EXTRA_OPTION_SCAN_STOPS); false: it sweeps on, the cursor picks one
static int16_t scan_cursor; // the cursor's bin while it sweeps on (the knob moves it)
static bool menu_down;      // MENU pressed while scanning: its release opens the scan page's menu, held: the cursor
static int8_t scan_resume;  // the scan page's menu open: the scan's direction, to scan again when back (0: none)
static bool sweep_paused;   // UP / DOWN while it sweeps: the sweep held (the bars and waterfall kept), again: on
static uint32_t sweep_at;   // the sweep's frequency for this frame (draw() runs per strip: taken at the top one)
static digit_entry_t entry = {
    .max = FREQ_DIGITS, .dot_after = FREQ_DOT_AFTER, .zero_fill = true, .ok_on_release = true};
static uint8_t held = 0; // UI_MODIFIER_x of the last key or rotary event
static bool green_down = false;
static bool red_down = false;

// What the S meter shows: nothing until there is a receiver (plug the RSSI in here)
static void vfo_screen_signal(s_meter_data_t *meter)
{
    s_meter_set_signal(meter, frame_signal_dbm());
    meter->open = frame_receiving();
}

bool vfo_screen_draw_entry(int32_t x, int32_t y, const font_t *font)
{
    if (!digit_entry_active(&entry)) {
        return false;
    }
    (void)digit_entry_draw_font(&entry, x, y, font);
    return true;
}

bool vfo_screen_editing_tx(void)
{
    return editing_tx;
}

bool vfo_screen_typing(void)
{
    return digit_entry_active(&entry);
}

int vfo_screen_current(void)
{
    return (settings.current_vfo_number == 1) ? 1 : 0;
}

static void vfo_power_off_save(void);
static void changed(void);

codeplug_channel_t *vfo_screen_vfo(int vfo)
{
    vfo = (vfo == 1) ? 1 : 0;
    if (!loaded[vfo]) {
        power_off_save_register(vfo_power_off_save);
        codeplug_read_vfo(vfo, &vfos[vfo]);
        if (vfos[vfo].libre_dmr_power == 0) {
            vfos[vfo].libre_dmr_power = (uint8_t)(settings.tx_power_level + 1); // its own from the default power on
        }
        loaded[vfo] = true;
    }
    return &vfos[vfo];
}

// Power To All (codeplug_set_all_power() wrote it in the codeplug): the VFOs in RAM take it too, keeping their other
// changes for the power off
void vfo_screen_set_power(uint8_t power)
{
    for (int v = 0; v < 2; v++) {
        if (loaded[v]) {
            vfos[v].libre_dmr_power = power;
        }
    }
}

void vfo_screen_save(int vfo)
{
    vfo = (vfo == 1) ? 1 : 0;
    codeplug_write_vfo(vfo, vfo_screen_vfo(vfo));
    dirty[vfo] = false;
}

// At power off (power_off_save_register()): the VFOs changed here
static void vfo_power_off_save(void)
{
    for (int v = 0; v < 2; v++) {
        if (dirty[v] && loaded[v]) {
            dirty[v] = false;
            codeplug_write_vfo(v, &vfos[v]);
        }
    }
}

static codeplug_channel_t *vfo(void)
{
    return vfo_screen_vfo(vfo_screen_current());
}

unsigned vfo_screen_step(void)
{
    return vfo_screen_step_of(vfo());
}

static void compute_radio_channel(void)
{
    memcpy(&radio_ch, vfo(), sizeof(radio_ch)); // with the VFO's own power (0: the radio's), as vfo_power() shows
    tx_target_apply(&radio_ch, &target);
}

// The channel of the screen (ui_screen_t.channel): asked after each event, the same again changes nothing there
static const codeplug_channel_t *radio_channel(void)
{
    compute_radio_channel();
    lockouts_home_channel(&radio_ch);
    if (scan.active && sweeping) {
        memcpy(&sweep_ch, &radio_ch, sizeof(sweep_ch));
        sweep_ch.mode = CODEPLUG_MODE_FM;
        sweep_ch.flag4 = (uint8_t)((sweep_ch.flag4 | CODEPLUG_FLAG4_RX_ONLY) & ~FLAG4_BANDWIDTH_25K);
        sweep_ch.rx_tone = CODEPLUG_CSS_NONE;
        sweep_ch.tx_tone = CODEPLUG_CSS_NONE;
        return &sweep_ch;
    }
    return &radio_ch;
}

/* Tone scan (uiVFOMode.c toneScan(), started from the quick menu): the receive tone steps through the tones of the
   type chosen until the squelch opens with one (the speaker on), which becomes the transmit tone too; 200 ms a tone (a
   CTCSS tone 2 ms less a step up the list). A key stops it. */

#define TONE_SCAN_MS 200

static struct {
    bool active;
    int first; // positions of tones.c
    int last;
    int position;
} tone_scan;

static bool tone_in_type(uint16_t tone, int type) // type: 0 all, 1 CTCSS, 2 DCS, 3 inverted DCS
{
    bool dcs = (tone & TONES_DCS) != 0;
    bool inverted = (tone & TONES_DCS_INVERTED) != 0;

    return (type == 0) || ((type == 1) && !dcs) || ((type == 2) && dcs && !inverted) || ((type == 3) && inverted);
}

static void tone_scan_set(void)
{
    uint16_t tone = tones_at(tone_scan.position);

    vfo()->rx_tone = tone;
    ui_timer_start((tone & TONES_DCS) ? TONE_SCAN_MS : (uint32_t)(TONE_SCAN_MS - ((tone_scan.position - 1) * 2)));
}

void vfo_screen_tone_scan(int type)
{
    int current = tones_position(vfo()->rx_tone);

    tone_scan.first = 0;
    tone_scan.last = 0;
    for (int p = 1; p < tones_count(); p++) {
        if (tone_in_type(tones_at(p), type)) {
            tone_scan.first = (tone_scan.first == 0) ? p : tone_scan.first;
            tone_scan.last = p;
        }
    }
    if (tone_scan.first == 0) {
        return;
    }
    // from the tone after the current one when it is of the type, else from the first
    tone_scan.position = ((current >= tone_scan.first) && (current < tone_scan.last)) ? (current + 1) : tone_scan.first;
    tone_scan.active = true;
    settings.analog_filter_level = 1; // trxSetAnalogFilterLevel(ANALOG_FILTER_CSS): the tone opens the squelch
    tone_scan_set();
}

// The timer while scanning: found (the speaker on), else the next tone
static bool tone_scan_step(void)
{
    if (radio_audio_heard()) {
        vfo()->tx_tone = vfo()->rx_tone;
        tone_scan.active = false;
        changed();
        sound_play(SOUND_ACK);
        return true;
    }
    tone_scan.position = (tone_scan.position >= tone_scan.last) ? tone_scan.first : (tone_scan.position + 1);
    tone_scan_set();
    return true;
}

static void changed(void)
{
    dirty[vfo_screen_current()] = true;
}

void vfo_screen_mark_changed(int vfo)
{
    dirty[(vfo == 1) ? 1 : 0] = true;
}

static void set_home_mode(bool is_vfo)
{
    uint8_t number = (is_vfo ? VFO_SCREEN_MENU_VFO : VFO_SCREEN_MENU_CHANNEL);

    home_is_vfo = is_vfo;
    if (settings.initial_menu_number != number) {
        settings.initial_menu_number = number; // saved with the next settings save
        settings_changed();
    }
}

bool vfo_screen_is_home(void)
{
    return home_is_vfo;
}

// From the channel screen: the changes made there with the keys are gone (channel_screen_forget_changes())
void vfo_screen_show(void)
{
    ui_home();
    channel_screen_forget_changes();
    ui_replace(&vfo_screen, NULL);
}

// To the channel screen: the channel as it is in the codeplug, without a TG or timeslot picked on the VFO
void vfo_screen_leave(void)
{
    ui_home(); // from the quick menu (VFO --> New Chan): back on this screen, whose enter() sets the VFO home
    set_home_mode(false);
    channel_screen_forget_changes();
    ui_replace(&channel_screen, NULL);
}

// The RX frequency set: TX moves along, the offset kept (as the editing grid's, #633), unless that leaves the bands
static void set_rx_keeping_offset(codeplug_channel_t *v, uint32_t rx)
{
    uint32_t tx = rx + (v->tx_freq - v->rx_freq);

    if (codeplug_frequency_is_valid(tx)) {
        v->tx_freq = tx;
    }
    v->rx_freq = rx;
}

// stepFrequency(): past the end of a band, to the start of the next one (or the end of the one before). TX stepped
// alone; RX stepped moves TX along
static void step_frequency(int steps, bool tx_frequency)
{
    codeplug_channel_t *v = vfo();

    editing_tx = tx_frequency;
    if (editing_tx) {
        uint32_t tx = vfo_screen_step_frequency(v, v->tx_freq, steps);

        if (!codeplug_frequency_is_valid(tx)) {
            return;
        }
        v->tx_freq = tx;
    } else {
        uint32_t rx = vfo_screen_step_frequency(v, v->rx_freq, steps);

        if (!codeplug_frequency_is_valid(rx)) {
            int count = (int)(sizeof(band_edges) / sizeof(band_edges[0]));
            int band = -1;

            for (int i = 0; i < count; i++) {
                if ((steps > 0) ? ((band < 0) && (band_edges[i][0] > rx)) : (band_edges[i][1] < rx)) {
                    band = i;
                }
            }
            if (band < 0) {
                return;
            }
            rx = band_edges[band][(steps > 0) ? 0 : 1];
        }
        set_rx_keeping_offset(v, rx);
    }
    changed();
}

// updateFrequency(): the entered frequency; TX alone, RX with TX along
static bool set_frequency(uint32_t frequency)
{
    codeplug_channel_t *v = vfo();

    if (!codeplug_frequency_is_valid(frequency)) {
        return false;
    }
    if (editing_tx) {
        v->tx_freq = frequency;
    } else {
        set_rx_keeping_offset(v, frequency);
    }
    changed();
    return true;
}

// A key while a frequency is being entered (or a digit that starts one); true: handled
static bool handle_entry(const ui_event_t *ev)
{
    int digit = ui_key_digit(ev->key);
    uint8_t sides = (UI_MODIFIER_SK1 | UI_MODIFIER_SK2);

    if (!digit_entry_active(&entry)) {
        if ((ev->type != UI_EVENT_KEY_PRESS) || (digit < 0) || (held & sides)) { // 0 first: under 100 MHz
            return false;
        }
    } else if ((digit >= 0) && (held & sides)) {
        return true;
    } else if ((ev->type == UI_EVENT_KEY_RELEASE) &&
               (((ev->key == UI_KEY_RED) && !red_down) || ((ev->key == UI_KEY_GREEN) && !green_down))) {
        return true; // its press was before the entry
    }
    if (ev->type == UI_EVENT_KEY_RELEASE) {
        red_down = red_down && (ev->key != UI_KEY_RED);
        green_down = green_down && (ev->key != UI_KEY_GREEN);
    }
    if (digit_entry_handle(&entry, ev, set_frequency)) {
        return true;
    }
    return digit_entry_active(&entry) && (ev->key != UI_KEY_SK1) && (ev->key != UI_KEY_SK2); // no other key
}

/* Scan */

// The VFO's scan limits; none set (or not valid): the band of the RX frequency
static void scan_range(uint32_t *low, uint32_t *high)
{
    int n = vfo_screen_current();
    uint32_t rx = vfo()->rx_freq;

    *low = settings.vfo_scan_low[n];
    *high = settings.vfo_scan_high[n];
    if ((*low < *high) && codeplug_frequency_is_valid(*low) && codeplug_frequency_is_valid(*high)) {
        return;
    }
    *low = rx;
    *high = rx;
    for (unsigned i = 0; i < (sizeof(band_edges) / sizeof(band_edges[0])); i++) {
        if ((rx >= band_edges[i][0]) && (rx <= band_edges[i][1])) {
            *low = band_edges[i][0];
            *high = band_edges[i][1];
        }
    }
}

static scan_kind_t scan_kind(void)
{
    return scan_kind_of(vfo()->mode);
}

static uint32_t scan_dwell(void)
{
    return scan_dwell_ms(scan_kind());
}

int vfo_screen_scanning(void)
{
    return scan_on_signal(&scan) ? 2 : (scan.active ? 1 : 0);
}

// Skipped with * (nuisance delete, scan_skipped_frequencies): until cleared in the quick menu or power off
static bool scan_skipped(uint32_t frequency)
{
    return scan_skipped_has(&scan_skipped_frequencies, frequency) || scan_skip_has(frequency);
}

#define SCAN_CURSOR_PEAK_DB 8 // a bin this much over the noise: the cursor on its strongest point
#define SWEEP_SETTLE_MS 10 // a point's wait: 5 ms smeared signals into the next points, 10 read as 20 did

/* The scan's sweep: the radio steps over the range itself (radio_sweep_start(), 10 ms a point, on an FM copy of the
   VFO: sweep_ch) and stops at a point over the noise (and the threshold). The VFO then goes there, on its own mode,
   and the scan checks it as a step (scan_tick(): a carrier, a sync, the pause); nothing there: the sweep goes on from
   the next point. A full channel change at each step only where there may be a signal. */
static void sweep_from(uint32_t frequency, int ahead)
{
    uint32_t low;
    uint32_t high;
    uint32_t step = vfo_screen_step_of(vfo());
    radio_sweep_t sweep = {0};
    int32_t index;

    scan_range(&low, &high);
    if (step == RADIO_STEP_8K33) { // on the channels: from the first in the range
        uint32_t number = radio_8k33_number(low);
        uint32_t last = radio_8k33_number(high);

        number += (radio_8k33_frequency(number) < low) ? 1U : 0U;
        last -= (radio_8k33_frequency(last) > high) ? 1U : 0U;
        low = radio_8k33_frequency(number);
        sweep.count = (last - number) + 1U;
    } else {
        sweep.count = ((high - low) / step) + 1;
    }
    sweep.first = low;
    sweep.step = step;
    sweep.bins = SCAN_VIEW_BINS;
    sweep.settle_ms = SWEEP_SETTLE_MS;
    sweep.direction = scan.direction;
    sweep.trigger = scan_stops;
    sweep.threshold_dbm = (int16_t)scan_threshold();
    if (step == RADIO_STEP_8K33) {
        index = (frequency >= low) ? (int32_t)(radio_8k33_number(frequency) - radio_8k33_number(low)) : 0;
    } else {
        index = (frequency >= low) ? (int32_t)((frequency - low) / step) : 0;
    }
    index += ahead * scan.direction;
    index = (index < 0) ? (int32_t)(sweep.count - 1) : ((index >= (int32_t)sweep.count) ? 0 : index);
    sweeping = radio_sweep_start(&sweep, (uint32_t)index);
    sweep_paused = false;
}

// The scan ended (a key, the PTT, the screen left): the sweep too. Stopping on signals the VFO stays where the scan
// was, as a scan of steps leaves it (not for the scan page's menu: the scan goes on from there); sweeping on it never
// left the VFO's frequency
static void sweep_end(void)
{
    uint32_t at = radio_sweep_position();

    if (!sweeping) {
        return;
    }
    sweeping = false;
    sweep_paused = false;
    radio_sweep_stop();
    if (scan_stops && (scan_resume == 0) && (at != 0) && codeplug_frequency_is_valid(at)) {
        vfo()->rx_freq = at;
        changed();
    }
}

static void scan_begin(int direction)
{
    uint32_t low;
    uint32_t high;
    codeplug_channel_t *v = vfo();

    scan_range(&low, &high);
    if (low >= high) {
        ui_key_beep(SOUND_ERROR);
        return;
    }
    digit_entry_stop(&entry);
    editing_tx = false;
    if ((v->rx_freq < low) || (v->rx_freq > high)) {
        v->rx_freq = (direction > 0) ? low : high; // into the range
        changed();
    }
    scan_stops = extra_option(EXTRA_OPTION_SCAN_STOPS);
    scan_start(&scan, scan_dwell(), direction);
    scan_view_start(&scan_page, false, low, high);
    scan_page.near = 2U * vfo_screen_step_of(v); // a signal's points beside it: one recent signal
    sweep_from(v->rx_freq, 0);
    scan_cursor = (int16_t)scan_view_bin(&scan_page, v->rx_freq);
    scan_cursor = (scan_cursor < 0) ? 0 : scan_cursor;
    menu_down = false;
}

// The cursor's frequency: its bin's middle, on the VFO's step
static uint32_t cursor_frequency(void)
{
    uint32_t low;
    uint32_t high;
    uint32_t step = vfo_screen_step_of(vfo());
    uint32_t f;

    scan_range(&low, &high);
    f = low + (uint32_t)(((uint64_t)(high - low + 1) * ((2U * (uint32_t)scan_cursor) + 1U)) / (2U * SCAN_VIEW_BINS));
    if (step == RADIO_STEP_8K33) {
        f = radio_8k33_frequency(radio_8k33_number(f));
        f = (f < low) ? vfo_screen_step_frequency(vfo(), f, 1) : f;
        return (f > high) ? vfo_screen_step_frequency(vfo(), f, -1) : f;
    }
    f = low + (((f - low) + (step / 2U)) / step) * step;
    return (f > high) ? high : f;
}

// MENU while it sweeps on: the scan ends there, the VFO on the cursor's frequency; a signal standing out of the noise
// in its bin: on that signal's point (the strongest of the bin), not a step or two off it
static void tune_cursor(void)
{
    uint32_t f = cursor_frequency();
    int floor = scan_view_floor(&scan_page);
    uint8_t stored = scan_page.bins[scan_cursor];

    if ((stored != 0) && (floor != 0) && (((int)stored - 200) >= (floor + SCAN_CURSOR_PEAK_DB))) {
        uint32_t peak = radio_sweep_peak((uint16_t)scan_cursor);

        f = (peak != 0) ? peak : f;
    }

    sweeping = false;
    radio_sweep_stop();
    scan_stop(&scan);
    if (codeplug_frequency_is_valid(f)) {
        vfo()->rx_freq = f;
    }
    changed();
}

static bool sweeping_on(void)
{
    return scan.active && sweeping && !scan_stops;
}

// On the timer while scanning; true: redraw. The VFO is saved when the scan ends, not at each step
static bool scan_step(void)
{
    bool was_active = scan.active;
    uint32_t f;

    if (sweeping && sweep_paused) {
        return false;
    }
    if (sweeping) {
        uint8_t signals[SCAN_VIEW_BINS];
        uint32_t passes = radio_sweep_read(signals, SCAN_VIEW_BINS);

        scan_view_sweep(&scan_page, signals, passes, vfo()->rx_freq, scan_threshold());
        if (radio_sweep_found(&f)) {
            if (scan_skipped(f)) { // left out with *: on past it
                sweep_from(f, 1);
                return true;
            }
            sweeping = false; // the VFO there, checked as a step
            vfo()->rx_freq = f;
            changed();
            scan_moved(&scan, scan_dwell());
        }
        return true;
    }
    if (!scan_tick(&scan, scan_kind())) {
        return was_active && !scan.active;
    }
    uint16_t samples;
    uint8_t peak = radio_scan_peak(&samples); // DMR / P25: read every few ms; else the last reading

    scan_view_reading(&scan_page, vfo()->rx_freq, (samples > 0) ? peak : radio_signal_raw(), vfo()->rx_freq);
    sweep_from(vfo()->rx_freq, 1); // nothing more here: sweeping on from the next point
    if (!sweeping) {
        scan_stop(&scan);
    }
    return true;
}

static void switch_vfo(void)
{
    settings.current_vfo_number = (uint8_t)(1 - vfo_screen_current());
    settings_changed();
    editing_tx = false;
}

// The first choice of each gets the first item beep (uiVFOMode.c): FM, TS1, 25 kHz. The mode: FM, AM, USB, LSB, DMR
static void toggle_mode(void)
{
    codeplug_channel_t *v = vfo();

    uint8_t old_mode = v->mode;

    v->mode = codeplug_mode_step(v->mode, 1);
    vfo_screen_step_mode_changed(v, old_mode);
    ui_key_beep((v->mode == CODEPLUG_MODE_FM) ? SOUND_KEY_FIRST_ITEM : SOUND_KEY);
    changed();
}

// DMR: the timeslot, kept as the manual override (tx_target.c); FM: the bandwidth
static void toggle_ts_or_bandwidth(void)
{
    codeplug_channel_t *v = vfo();

    if (v->mode == CODEPLUG_MODE_DMR) {
        tx_target_toggle_timeslot(v);
        compute_radio_channel();
        ui_key_beep((target.timeslot == 2) ? SOUND_KEY_FIRST_ITEM : SOUND_KEY); // back to TS1
        return;
    }
    if (v->mode != CODEPLUG_MODE_FM) {
        return; // AM and SSB have their own filters
    }
    v->flag4 ^= FLAG4_BANDWIDTH_25K;
    ui_key_beep((v->flag4 & FLAG4_BANDWIDTH_25K) ? SOUND_KEY_FIRST_ITEM : SOUND_KEY);
    changed();
}

// The power of a VFO: its own (libre_dmr_power 1 - 10, kept with it), else (0, as written before) the radio's
static int vfo_power(const codeplug_channel_t *v)
{
    int level = (v->libre_dmr_power != 0) ? (v->libre_dmr_power - 1) : settings.tx_power_level;

    return (level <= POWER_USER) ? level : POWER_USER;
}

// Each VFO its own power: A and B apart
static void change_power(int direction, bool to_user)
{
    codeplug_channel_t *v = vfo();
    int level = vfo_power(v);

    if (to_user) {
        level = POWER_USER;
    } else if (direction > 0) {
        level = (level < POWER_LEVEL_MAX) ? (level + 1) : level;
    } else {
        level = (level > 0) ? (((level > POWER_LEVEL_MAX) ? POWER_LEVEL_MAX : level) - 1) : 0;
    }
    if (level != vfo_power(v) || (v->libre_dmr_power == 0)) {
        v->libre_dmr_power = (uint8_t)(level + 1);
        changed();
    }
    if (level == 0) {
        ui_key_beep(SOUND_KEY_FIRST_ITEM); // the lowest power (uiChannelMode.c / uiVFOMode.c)
    }
}

// The TG list key (group_pick.c): the VFO's TG list, kept as its other key changes; the TG and timeslot picked on it
// give way (its own contact again, as after a TG list change in its details, #516)
static void set_group(uint8_t number)
{
    if (vfo()->rx_group_list != number) {
        vfo()->rx_group_list = number;
        tx_target_vfo_forget(vfo_screen_current());
        changed();
    }
}

// FM, AM, USB, LSB (the squelch, DTMF entry); else DMR
static bool v_is_fm(void)
{
    return codeplug_mode_is_analog(vfo()->mode);
}

// uiVFOMode.c: from the band's default when the VFO has none (0), then its own (1 .. 21: 0 .. 100 %)
static void change_squelch(int direction)
{
    codeplug_channel_t *v = vfo();
    int sql = (v->sql != 0) ? v->sql : settings.squelch_defaults[radio_band_of(v->rx_freq)];

    v->sql = (uint8_t)CLAMP(sql + direction, SQUELCH_MIN, SQUELCH_MAX);
    if (v->sql == SQUELCH_MIN) {
        ui_key_beep(SOUND_KEY_FIRST_ITEM);
    }
    changed();
}

static void enter(void *arg)
{
    (void)arg;
    ysf_hash_cancel();
    set_home_mode(true);
    green_down = red_down = false;
    held = 0;
    scan_on_boot_enter(dual_watch_show()); // dual watch on: shown over this screen, its selected path this VFO
    if ((arg == NULL) && (scan_resume != 0)) { // back from the scan page's menu: on with its settings
        int8_t direction = scan_resume;
        int16_t cursor = scan_cursor;

        scan_resume = 0;
        scan_begin(direction);
        scan_cursor = cursor; // where it was (the range may have moved: kept within it)
        scan_cursor = (scan_cursor >= SCAN_VIEW_BINS) ? (SCAN_VIEW_BINS - 1) : scan_cursor;
    }
}

static void leave(void)
{
    ysf_hash_cancel();
    scan_stop(&scan);
    sweep_end();
    digit_entry_stop(&entry);
}

// SK2 while a call is shown: transmit to its TG (a private call: to the caller) on its timeslot
static void reply_to_call(void)
{
    dmr_call_t call;

    if (v_is_fm() || !dmr_call(&call)) {
        return;
    }

    bool pc = ((call.tg_or_pc >> 24) == TX_TARGET_PC_FLAG);
    uint32_t id = (pc ? call.source : call.tg_or_pc) & CODEPLUG_CONTACT_ID_MAX;
    uint32_t packed = id | (pc ? ((uint32_t)TX_TARGET_PC_FLAG << 24) : 0);

    if ((packed == target.id) && ((call.timeslot + 1) == target.timeslot)) {
        return;
    }
    tx_target_set(id, pc);
    tx_target_set_timeslot(call.timeslot + 1);
    ui_key_beep(SOUND_ACK);
}

// YSF, # (number_entry_open_dgid()): the VFO's DG-ID, kept as its other changes
static void set_dgid(uint8_t dgid)
{
    codeplug_set_ysf_dgid(vfo(), dgid);
    changed();
}

static bool do_action(keymap_action_t action)
{
    switch (action) {
        case KEYMAP_NUMBER_ENTRY:
            if (vfo()->mode == CODEPLUG_MODE_YSF) {
                number_entry_open_dgid(codeplug_ysf_dgid(vfo()), set_dgid); // YSF has no TG: its DG-ID
            } else if (vfo()->mode == CODEPLUG_MODE_DSTAR) {
                ui_push(&pick_list_screen, (void *)&dstar_your_list); // D-STAR has no TG: YOUR (#524)
            } else {
                ui_push(&number_entry_screen, (!v_is_fm()) ? NUMBER_ENTRY_TX_TARGET : NUMBER_ENTRY_DTMF);
            }
            return false;
        case KEYMAP_CONTACT_LIST:
            contacts_open_quick_list(v_is_fm());
            return false;
        case KEYMAP_TS_OR_BANDWIDTH:
            if (!lockouts_followed_group(false)) {
                toggle_ts_or_bandwidth();
            }
            return true;
        case KEYMAP_TS_CLEAR:
            if (!lockouts_followed_group(true) && !v_is_fm()) {
                tx_target_clear_timeslot();
            }
            return true;
        case KEYMAP_MODE:
            toggle_mode();
            return true;
        case KEYMAP_TG_OR_SQUELCH_UP:
        case KEYMAP_TG_OR_SQUELCH_DOWN: {
            int step = (action == KEYMAP_TG_OR_SQUELCH_UP) ? 1 : -1;

            if (v_is_fm()) {
                change_squelch(step);
            } else if (tx_target_step_group(vfo(), step) == 0) {
                ui_key_beep(SOUND_KEY_FIRST_ITEM);
            }
            return true;
        }
        case KEYMAP_POWER_UP:
        case KEYMAP_POWER_DOWN:
            change_power(((action == KEYMAP_POWER_UP) ? 1 : -1), false);
            return true;
        case KEYMAP_POWER_USER:
            change_power(1, true);
            return true;
        case KEYMAP_TX_UP: // SK2 + up / down: the RX (upper) or the TX (lower) frequency is the one changed
        case KEYMAP_TX_DOWN:
            editing_tx = (action == KEYMAP_TX_DOWN);
            return true;
        case KEYMAP_TG_FROM_CALL:
            reply_to_call();
            return true;
        case KEYMAP_SCAN:
        case KEYMAP_SCAN_DOWN:
            scan_begin((action == KEYMAP_SCAN) ? 1 : -1);
            return true;
        case KEYMAP_APRS_TOGGLE:
            aprs_toggle();
            return true;
        case KEYMAP_APRS_SEND:
            aprs_send();
            return true;
        case KEYMAP_FM_RADIO:
            ui_push(&fm_radio_screen, NULL);
            return false;
        case KEYMAP_LOCK:
            lock_screen_lock(true, lock_screen_is_ptt_locked());
            return true;
        case KEYMAP_P25_HOLD:
            (void)lockouts_hold_followed_group();
            return true;
        case KEYMAP_TG_LIST:
            (void)group_pick_open(vfo()->mode, vfo()->rx_group_list, set_group);
            return false;
        case KEYMAP_IDENTIFY:
            ident_screen_open();
            return false;
        case KEYMAP_DUAL_WATCH: // on: its screen over this one, this VFO its selected path (off: dual_watch.c)
            dual_watch_set(true);
            (void)dual_watch_show();
            return false;
        case KEYMAP_MONITOR:
        case KEYMAP_MONITOR_HOLD: {
            bool on = (action == KEYMAP_MONITOR) ? !radio_monitoring() : keymap_held();

            if (on && codeplug_mode_is_digital(vfo()->mode)) {
                ui_notify(TEXT_KEY_MONITOR, TEXT_MONITOR_ANALOG_ONLY, UI_NOTICE_INFO, MONITOR_NOTICE_MS);
            } else {
                radio_monitor(on ? vfo() : NULL);
            }
            return true;
        }
        default:
            return false;
    }
}

static bool handle_key(const ui_event_t *ev)
{
    keymap_action_t action = keymap_action(ev, KEYMAP_SCREEN_VFO);
    bool press = (ev->type == UI_EVENT_KEY_PRESS) || (ev->type == UI_EVENT_KEY_REPEAT);

    if (ev->type == UI_EVENT_KEY_PRESS) {
        green_down |= (ev->key == UI_KEY_GREEN);
        red_down |= (ev->key == UI_KEY_RED);
    }

    if (handle_entry(ev)) {
        return true;
    }
    if (action != KEYMAP_NONE) {
        green_down = green_down && (ev->key != UI_KEY_GREEN); // the shortcut's key: not the menu or leaving on its
        red_down = red_down && (ev->key != UI_KEY_RED);       // release (SK2 + the right key)
        return do_action(action);
    }
    if (quick_keys_home(ev)) {
        return true;
    }

    switch (ev->key) {
        case UI_KEY_SK1:
        case UI_KEY_SK2:
            return true; // SK1 + SK2: the frequencies swapped while held
        case UI_KEY_UP:
        case UI_KEY_DOWN:
            if (!press || (held & (UI_MODIFIER_SK1 | UI_MODIFIER_SK2))) {
                return false;
            }
            step_frequency(((ev->key == UI_KEY_UP) ? 1 : -1), editing_tx); // the one chosen (SK2 + up / down)
            return true;
        case UI_KEY_GREEN:
            // held: the VFO's grid; a press: the main menu (with SK2: the VFO's details)
            if ((ev->type == UI_EVENT_KEY_LONG) && green_down) {
                green_down = false;
                ui_push(&channel_grid_screen, NULL);
            } else if ((ev->type == UI_EVENT_KEY_RELEASE) && green_down) {
                green_down = false;
                if (ev->modifiers & UI_MODIFIER_SK2) {
                    ui_push(&channel_details_screen, NULL);
                } else {
                    ui_push(&list_screen, (void *)&main_menu);
                }
            }
            return false;
        case UI_KEY_RED:
            if ((ev->type == UI_EVENT_KEY_LONG) && red_down) {
                red_down = false;
                switch_vfo();
                return true;
            }
            if ((ev->type == UI_EVENT_KEY_RELEASE) && red_down) {
                red_down = false;
                vfo_screen_leave();
            }
            return false;
        default:
            break;
    }
    return false;
}

/* The scan page's menu (MENU held while scanning, docs/ui-design.md): what the scan does, changed without leaving it
   for long (the scan is on again with them when the menu is left: enter()) */
static void format_mhz_short(uint32_t frequency, char *out, size_t size);

static void menu_stops_format(char *buffer, size_t size)
{
    snprintf(buffer, size, "%s", text(extra_option(EXTRA_OPTION_SCAN_STOPS) ? TEXT_ON : TEXT_OFF));
}

static void menu_stops_change(int direction, uint8_t modifiers)
{
    (void)direction;
    (void)modifiers;
    extra_option_set(EXTRA_OPTION_SCAN_STOPS, !extra_option(EXTRA_OPTION_SCAN_STOPS));
}

static void menu_threshold_format(char *buffer, size_t size)
{
    int dbm = scan_threshold();

    if (dbm == 0) {
        snprintf(buffer, size, "%s", text(TEXT_OFF));
    } else {
        snprintf(buffer, size, "%d dBm", dbm);
    }
}

static void menu_threshold_change(int direction, uint8_t modifiers)
{
    (void)modifiers;
    scan_threshold_step(direction);
}

// A limit of the range set (10 Hz): refused (an error beep) when the range would not be valid
static bool range_set(bool high_edge, uint32_t frequency)
{
    int n = vfo_screen_current();
    uint32_t low;
    uint32_t high;

    scan_range(&low, &high);
    *(high_edge ? &high : &low) = frequency;
    if ((low >= high) || !codeplug_frequency_is_valid(low) || !codeplug_frequency_is_valid(high)) {
        ui_key_beep(SOUND_ERROR);
        return false;
    }
    settings.vfo_scan_low[n] = low;
    settings.vfo_scan_high[n] = high;
    return true;
}

// A limit of the range: 1 MHz a step (a side key held: the VFO's step); the range kept valid
static void range_change(bool high_edge, int direction, uint8_t modifiers)
{
    uint32_t low;
    uint32_t high;
    uint32_t step = (modifiers & (UI_MODIFIER_SK1 | UI_MODIFIER_SK2)) ? vfo_screen_step_of(vfo()) : 100000U;
    uint32_t edge;

    scan_range(&low, &high);
    edge = high_edge ? high : low;
    if ((direction < 0) && (edge < step)) {
        ui_key_beep(SOUND_ERROR);
        return;
    }
    (void)range_set(high_edge, (direction > 0) ? (edge + step) : (edge - step));
}

static void menu_low_format(char *buffer, size_t size)
{
    uint32_t low;
    uint32_t high;

    scan_range(&low, &high);
    format_mhz_short(low, buffer, size);
}

static void menu_high_format(char *buffer, size_t size)
{
    uint32_t low;
    uint32_t high;

    scan_range(&low, &high);
    format_mhz_short(high, buffer, size);
}

static void menu_low_change(int direction, uint8_t modifiers)
{
    range_change(false, direction, modifiers);
}

static void menu_high_change(int direction, uint8_t modifiers)
{
    range_change(true, direction, modifiers);
}

// The limits typed (#717): the menu key on them
static uint32_t range_low(void)
{
    uint32_t low;
    uint32_t high;

    scan_range(&low, &high);
    return low;
}

static uint32_t range_high(void)
{
    uint32_t low;
    uint32_t high;

    scan_range(&low, &high);
    return high;
}

static bool set_low(uint32_t frequency)
{
    if (range_set(false, frequency)) {
        settings_changed();
        return true;
    }
    return false;
}

static bool set_high(uint32_t frequency)
{
    if (range_set(true, frequency)) {
        settings_changed();
        return true;
    }
    return false;
}

static const freq_entry_t low_entry = {TEXT_SCAN_FROM, range_low, set_low};
static const freq_entry_t high_entry = {TEXT_SCAN_TO, range_high, set_high};

static void menu_low_select(void)
{
    ui_push(&freq_entry_screen, (void *)&low_entry);
}

static void menu_high_select(void)
{
    ui_push(&freq_entry_screen, (void *)&high_entry);
}

// The VFO's step ("12.5 kHz")
static void menu_step_format(char *buffer, size_t size)
{
    unsigned step = vfo_screen_step_of(vfo()); // 10 Hz
    unsigned hundredths = step % 100;

    if (hundredths == 0) {
        snprintf(buffer, size, "%u kHz", step / 100);
    } else if ((hundredths % 10) == 0) {
        snprintf(buffer, size, "%u.%u kHz", step / 100, hundredths / 10);
    } else {
        snprintf(buffer, size, "%u.%02u kHz", step / 100, hundredths);
    }
}

static void menu_step_change(int direction, uint8_t modifiers)
{
    codeplug_channel_t *v = vfo();
    int count = (int)vfo_screen_step_count(v);
    int step = (int)((v->vfo_flag5 >> VFO_STEP_SHIFT) % VFO_SCREEN_STEPS) + direction;

    (void)modifiers;
    step = (step < 0) ? 0 : ((step >= count) ? (count - 1) : step);
    v->vfo_flag5 = (uint8_t)((v->vfo_flag5 & 0x0F) | (step << VFO_STEP_SHIFT));
    changed();
}

static const ui_custom_t menu_stops = {menu_stops_format, menu_stops_change, NULL, true};
static const ui_custom_t menu_threshold = {menu_threshold_format, menu_threshold_change, NULL, false};
static const ui_custom_t menu_low = {menu_low_format, menu_low_change, menu_low_select, false};
static const ui_custom_t menu_high = {menu_high_format, menu_high_change, menu_high_select, false};
static const ui_custom_t menu_step = {menu_step_format, menu_step_change, NULL, false};

static const ui_item_t scan_menu_items[] = {
    {TEXT_SCAN_STOP_ON_SIGNAL, ICONS_COUNT, UI_ITEM_CUSTOM, &menu_stops, NULL},
    {TEXT_SCAN_MODE, ICONS_COUNT, UI_ITEM_CHOICE, &options_scan_mode, NULL},
    {TEXT_SCAN_DELAY, ICONS_COUNT, UI_ITEM_NUMBER, &options_scan_delay, NULL},
    {TEXT_SCAN_THRESHOLD, ICONS_COUNT, UI_ITEM_CUSTOM, &menu_threshold, NULL},
    {TEXT_SCAN_FROM, ICONS_COUNT, UI_ITEM_CUSTOM, &menu_low, NULL},
    {TEXT_SCAN_TO, ICONS_COUNT, UI_ITEM_CUSTOM, &menu_high, NULL},
    {TEXT_STEPFREQ, ICONS_COUNT, UI_ITEM_CUSTOM, &menu_step, NULL},
    {TEXT_SCAN_LOCKOUTS, ICONS_COUNT, UI_ITEM_SCREEN, &pick_list_screen, (void *)&lockouts_list},
};

static const ui_list_t scan_menu = {
    .title = TEXT_SCAN_SETTINGS,
    .items = scan_menu_items,
    .count = (uint8_t)(sizeof(scan_menu_items) / sizeof(scan_menu_items[0])),
};

static bool handle_event(const ui_event_t *ev)
{
    switch (ev->type) {
        case UI_EVENT_KEY_PRESS:
        case UI_EVENT_KEY_LONG:
        case UI_EVENT_KEY_REPEAT:
        case UI_EVENT_KEY_RELEASE: {
            held = ev->modifiers;
            // MENU while scanning: a press the scan page's menu (on its release, as the main menu opens); held: to
            // the cursor's frequency sweeping on, else the scan ends where it is
            if (scan.active && (ev->key == UI_KEY_GREEN) && (ev->modifiers == 0)) {
                if (ev->type == UI_EVENT_KEY_PRESS) {
                    menu_down = true;
                } else if ((ev->type == UI_EVENT_KEY_LONG) && menu_down) {
                    menu_down = false;
                    if (sweeping_on()) {
                        tune_cursor();
                    } else {
                        scan_stop(&scan);
                        sweep_end();
                    }
                } else if ((ev->type == UI_EVENT_KEY_RELEASE) && menu_down) {
                    menu_down = false;
                    scan_resume = scan.direction;
                    ui_push(&list_screen, (void *)&scan_menu); // leave() ends the scan; enter() scans again
                }
                return true;
            }
            /* The scan page's arrows: UP / DOWN the threshold; LEFT / RIGHT hold the sweep and go on (RIGHT up, LEFT
               down), on a signal they go on as UP / DOWN do in the scan (scan_key(): the channel scan keeps those) */
            ui_event_t arrow = *ev;
            bool horizontal = (ev->key == UI_KEY_LEFT) || (ev->key == UI_KEY_RIGHT);

            if ((scan.active || scan.stopped) && (ev->modifiers == 0) &&
                ((ev->key == UI_KEY_UP) || (ev->key == UI_KEY_DOWN))) {
                if ((ev->type == UI_EVENT_KEY_PRESS) || (ev->type == UI_EVENT_KEY_REPEAT)) {
                    scan_threshold_step((ev->key == UI_KEY_UP) ? 1 : -1);
                }
                return true;
            }
            if (scan.active && sweeping && horizontal && (ev->modifiers == 0)) {
                if (ev->type == UI_EVENT_KEY_PRESS) {
                    if (sweep_paused) {
                        scan.direction = (int8_t)((ev->key == UI_KEY_RIGHT) ? 1 : -1);
                        sweep_from((sweep_at != 0) ? sweep_at : vfo()->rx_freq, 0);
                    } else {
                        sweep_at = radio_sweep_position();
                        radio_sweep_stop();
                        sweep_paused = true;
                    }
                }
                return true;
            }
            if ((scan.active || scan.stopped) && horizontal && (ev->modifiers == 0)) {
                arrow.key = (ev->key == UI_KEY_RIGHT) ? UI_KEY_UP : UI_KEY_DOWN; // the scan's go on
            }
            switch (scan_key(&scan, &arrow)) {
                case SCAN_KEY_SKIP:
                    ui_key_beep(scan_skipped_add(&scan_skipped_frequencies, vfo()->rx_freq) ? SOUND_KEY : SOUND_ERROR);
                    (void)keymap_action(ev, KEYMAP_SCREEN_VFO);
                    return true;
                case SCAN_KEY_SKIP_SAVED:
                    ui_key_beep(scan_skip_add(vfo()->rx_freq) ? SOUND_ACK : SOUND_ERROR);
                    // fall through
                case SCAN_KEY_USED:
                case SCAN_KEY_STOPPED:
                    (void)keymap_action(ev, KEYMAP_SCREEN_VFO); // keeps the side key state
                    return true;
                case SCAN_KEY_AGAIN:
                    (void)keymap_action(ev, KEYMAP_SCREEN_VFO);
                    scan_begin(scan.direction);
                    scan.move_now = true; // off the frequency it stopped on: its call may still be on
                    return true;
                default:
                    break;
            }
            bool card = scan_card_shown(&scan);

            return handle_key(ev) || (card != scan_card_shown(&scan)); // a key took the scan's card away
        }
        case UI_EVENT_ROTARY:
            held = ev->modifiers;
            if (sweeping_on()) { // the knob: the cursor
                int c = scan_cursor + ev->steps;

                scan_cursor = (int16_t)((c < 0) ? 0 : ((c >= SCAN_VIEW_BINS) ? (SCAN_VIEW_BINS - 1) : c));
                return true;
            }
            switch (scan_rotary(&scan, ev->steps)) {
                case SCAN_KEY_USED:
                    return true;
                case SCAN_KEY_AGAIN:
                    scan_begin(scan.direction);
                    scan.move_now = true; // off the frequency it stopped on: its call may still be on
                    return true;
                default:
                    break;
            }
            if (digit_entry_active(&entry)) {
                return false;
            }
            step_frequency(ev->steps, editing_tx); // the one chosen (SK2 + up / down)
            return true;
        case UI_EVENT_TIMER:
            if (scan_on_boot_take()) {
                scan_begin(1);
                ui_key_beep(SOUND_KEY); // nothing to scan: quiet, no error beep left for the next key
                return true;
            }
            if (tone_scan.active) {
                return tone_scan_step();
            }
            if (scan.active) {
                bool redraw = scan_step();
                bool was_on_signal = scan_page.on_signal;

                scan_view_track(&scan_page, scan_on_signal(&scan), vfo()->rx_freq, vfo()->rx_freq,
                                radio_signal_dbm());
                redraw = scan_view_changed(&scan) || (was_on_signal != scan_page.on_signal) || redraw;
                if (scan.active) {
                    ui_timer_start(SCAN_TICK_MS);
                }
                return redraw;
            }
            return false;
        case UI_EVENT_DATA:
            if ((ev->what & UI_DATA_CLI_SET) && cli_apply_set(vfo())) {
                changed(); // a test's values (cli_ui.c), as the keys would: saved at power off
                return true;
            }
            if ((ev->what & UI_DATA_AUTOLOCK) && !lock_screen_is_keypad_locked()) {
                lock_screen_auto_lock();
                return false;
            }
            if ((ev->what & UI_DATA_DUAL_WATCH) && dual_watch_show()) {
                return false; // the dual watch back after a scan (dual_watch_scan_ended())
            }
            return true; // the status bar shows the battery and the time, the S meter the signal
        default:
            return false;
    }
}

// The PTT transmits (a frequency being entered is dropped)
static bool handle(const ui_event_t *ev)
{
    bool redraw;

    scan_on_boot_input(ev);
    if (lock_screen_filter(ev)) {
        return false;
    }
    {
        ysf_hash_result_t hash =
            ysf_hash_event(ev, (vfo()->mode == CODEPLUG_MODE_YSF), scan.active || tone_scan.active,
                           keymap_action(ev, KEYMAP_SCREEN_VFO) == KEYMAP_NUMBER_ENTRY);

        if (hash == YSF_HASH_WAIT) {
            return true;
        }
        if (hash == YSF_HASH_DOUBLE) {
            ui_push(&number_entry_screen, NUMBER_ENTRY_YSF_ROOM);
            return true;
        }
        if (hash == YSF_HASH_SINGLE) {
            do_action(KEYMAP_NUMBER_ENTRY);
            return true;
        }
    }
    if (tone_scan.active && ((ev->type == UI_EVENT_KEY_PRESS) || (ev->type == UI_EVENT_ROTARY))) {
        tone_scan.active = false; // a key stops it, on the tone it was at
        changed();
        if (ev->key != UI_KEY_PTT) {
            return true;
        }
    }
    if ((ev->type == UI_EVENT_KEY_PRESS) && (ev->key == UI_KEY_PTT)) {
        char name[16];

        scan_stop(&scan);
        sweep_end();
        digit_entry_stop(&entry);
        snprintf(name, sizeof(name), "VFO %c", (vfo_screen_current() == 0) ? 'A' : 'B');
        tx_screen_open("VFO", name, &radio_ch);
        return false;
    }
    redraw = handle_event(ev);
    if (sweeping && !scan.active) { // a key stopped the scan while it swept
        sweep_end();
        redraw = true;
    }
    return redraw;
}

static void draw_status_bar(const codeplug_channel_t *v)
{
    bars_status_t status = {0};
    s_meter_data_t meter = {0};

    vfo_screen_signal(&meter);
    status.state = meter.open ? BARS_RECEIVING : BARS_IDLE;
    status.scanning = scan.active || tone_scan.active;
    bars_draw_status(&status); // DMR's timeslot and colour code: in the bottom bar (draw_bottom())
}

// The power of the bottom bar; "Rx only" when the VFO can't transmit (AM, SSB, the aviation band, a P25 control channel)
static const char *power_text(const codeplug_channel_t *v)
{
    return (codeplug_mode_can_transmit(v->mode) && codeplug_frequency_can_transmit(v->tx_freq) &&
            !codeplug_channel_rx_only(v))
               ? bars_power_label(vfo_power(v))
               : text(TEXT_RX_ONLY);
}

// The digits a step changes, a ^ under each (rows high, its rows 1, 3, 5 ... pixels wide; green RX, red TX): from the largest place of the step to its
// last digit that is not 0 (xxx.xxxxx in 10 Hz units: 12.5 kHz three digits, 25 kHz two, 6.25 kHz three)
void vfo_screen_draw_step_marks(int32_t x, int32_t y, const char *frequency, const freq_style_t *style, unsigned step,
                                bool tx, int rows)
{
    unsigned high = 1; // the largest place not over the step
    unsigned low = 1;  // the last place of the step that is not 0
    int first = 5;     // their decimals
    int last = 5;
    const char *dot = strchr(frequency, '.');

    if ((step == 0) || !dot) {
        return;
    }
    while (((high * 10) <= step) && (first > 1)) {
        high *= 10;
        first--;
    }
    while (((step % (low * 10)) == 0) && (last > first)) {
        low *= 10;
        last--;
    }
    size_t from = (size_t)(dot - frequency) + (size_t)first;
    size_t to = (size_t)(dot - frequency) + (size_t)last + 1;
    const font_t *font = style->large;
    int32_t room = font->line_height - font->ascent; // under the baseline: the marks near it
    int32_t top = y + font->ascent + ((room > rows) ? MIN((room - rows) / 2, 3) : 0);

    for (size_t at = from; at < to; at++) {
        int32_t middle = x + ((freq_text_width(style, frequency, at) + freq_text_width(style, frequency, at + 1)) / 2);

        for (int row = 0; row < rows; row++) {
            draw_fill_rect(middle - row, top + row, (2 * row) + 1, 1, (tx ? THEME_COLOUR_TX : THEME_COLOUR_RX));
        }
    }
}

// A frequency (10 Hz units) in MHz without the zeros at its end, to the kHz: 280, 144.5, 438.125 (the scan's range)
static void format_mhz_short(uint32_t frequency, char *out, size_t size)
{
    unsigned khz = (unsigned)((frequency % 100000) / 100);
    int decimals = 3;

    while ((decimals > 0) && (khz % 10 == 0)) {
        khz /= 10;
        decimals--;
    }
    unsigned long mhz = (unsigned long)(frequency / 100000);

    if (decimals == 0) {
        snprintf(out, size, "%lu", mhz);
    } else {
        snprintf(out, size, (decimals == 1) ? "%lu.%01u" : ((decimals == 2) ? "%lu.%02u" : "%lu.%03u"), mhz, khz);
    }
}

// A frequency card (widgets.h): its colour edge (green RX, red TX), "RX" / "TX" and "MHz" in its top corners, the
// frequency large under them (the digits typed while entering it). The one the keys change: in the text colour, the
// digits of its step marked (^).
static void draw_frequency(int32_t card_y, bool is_tx, uint32_t frequency, unsigned step)
{
    const freq_style_t *style = &FREQ_STYLE_VFO;
    bool selected = (editing_tx == is_tx);
    uint16_t lit = theme_colour(is_tx ? THEME_COLOUR_TX : THEME_COLOUR_RX);
    uint16_t colour = selected ? lit : card_edge_dimmed(lit); // the one the keys change lit, the other one dimmed
    int32_t y = card_y + FREQ_BASELINE - style->large->ascent; // the large digits' line top
    char buffer[16];

    if (!fb_window_rows(card_y, card_y + FREQ_CARD_H + STEP_MARK_ROWS + 4)) { // the step marks may reach under it
        return;
    }
    // the edge and the RX / TX label in that colour
    card_draw(card_y, card_y + FREQ_CARD_H, CARD_RADIUS, true, colour);
    font_draw_text(FREQ_IN_X, card_y + 3, text(is_tx ? TEXT_UI_TX : TEXT_UI_RX), &font_roboto12_bold, FONT_ALIGN_LEFT,
                   colour);
    draw_text(FB_WIDTH - WIDGET_SAFE - 8, card_y + 3, "MHz", FREQ_UNIT_FONT, FONT_ALIGN_RIGHT, THEME_COLOUR_TEXT_DIM);
    digit_entry_format_frequency(frequency, buffer, sizeof(buffer));
    if (selected && digit_entry_active(&entry)) {
        (void)digit_entry_draw_freq(&entry, FREQ_IN_X, y, style); // its own cursor
        return;
    }
    (void)freq_text_draw(FREQ_IN_X, y, buffer, style, (selected ? THEME_COLOUR_TEXT : THEME_COLOUR_TEXT_LABEL));

    // The one the keys and the knob change: the digits of its step marked
    if (selected) {
        vfo_screen_draw_step_marks(FREQ_IN_X, y, buffer, style, step, is_tx, STEP_MARK_ROWS);
    }
}

static void draw_mode_bar(const codeplug_channel_t *v);

// While scanning (and stopped on a signal): the scan page (scan_view.h) instead of the VFO's, its range in the header,
// the scan's state in the bottom bar
static void draw_scan_page(const codeplug_channel_t *v)
{
    uint32_t low;
    uint32_t high;
    scan_card_t card;
    char state[32];
    char name[48];
    char range[32];
    char low_text[12];
    char high_text[12];
    scan_view_page_t page = {0};
    bars_hint_t menu_hint = {BARS_KEY_MENU, text(TEXT_MENU)};
    bars_hint_t back_hint = {BARS_KEY_BACK, text(TEXT_UI_BACK)};
    qso_summary_t summary;
    char cursor_text[16];
    char mode_text[16];
    char tone_text[12];

    scan_range(&low, &high);
    format_mhz_short(low, low_text, sizeof(low_text));
    format_mhz_short(high, high_text, sizeof(high_text));
    snprintf(range, sizeof(range), "%s - %s", low_text, high_text);
    scan_card_fill(&scan, &card, state, sizeof(state)); // its title: the state, in the header after the VFO
    if (sweep_paused) {
        snprintf(state, sizeof(state), "%s", text(TEXT_SCAN_PAUSED));
    }
    snprintf(name, sizeof(name), "VFO %c  %s", (vfo_screen_current() == 0) ? 'A' : 'B', state);
    page.left = name;
    page.right = range;
    page.threshold = scan_threshold();
    if (fb_window_rows(0, 1) && !sweep_paused) { // the frame's first strip: the sweep's place for all of it
        sweep_at = radio_sweep_position();
    }
    if (sweeping_on()) { // the cursor where the knob put it
        page.cursor = cursor_frequency();
    } else if (sweeping || !scan_on_signal(&scan)) { // stopping on signals: the cursor goes with the sweep (or checks)
        page.cursor = (sweeping && (sweep_at != 0)) ? sweep_at : v->rx_freq;
    } else { // standing on a signal: the stop
        page.cursor = v->rx_freq;
        page.stop = v->rx_freq;
        page.frequency = v->rx_freq;
        page.dbm = radio_signal_dbm();
        if (qso_panel_summary(v->mode, &summary)) {
            page.info_title = summary.title;
            page.info_text = summary.text[0] ? summary.text : NULL;
            page.info_line = summary.line[0] ? summary.line : NULL;
        } else { // FM (a digital mode before its caller is known): the mode and bandwidth, the VFO's tone
            snprintf(mode_text, sizeof(mode_text), "%s %s", codeplug_mode_name(v->mode),
                     ((v->mode == CODEPLUG_MODE_FM) && (v->flag4 & FLAG4_BANDWIDTH_25K)) ? "25K" : "12.5K");
            page.chips[0] = mode_text;
            tones_format(v->rx_tone, tone_text, sizeof(tone_text));
            page.chips[1] = tone_text[0] ? tone_text : NULL;
        }
    }
    digit_entry_format_frequency(page.cursor, cursor_text, sizeof(cursor_text));
    page.cursor_label = cursor_text;
    scan_view_draw(&scan_page, &page);
    bars_draw_hints(&menu_hint, NULL, &back_hint); // the scan page's keys: its menu, the way out
}

static void draw(void)
{
    const codeplug_channel_t *v = vfo();
    bool swapped = ((held & (UI_MODIFIER_SK1 | UI_MODIFIER_SK2)) == (UI_MODIFIER_SK1 | UI_MODIFIER_SK2));
    uint32_t rx = (swapped ? v->tx_freq : v->rx_freq);
    uint32_t tx = (swapped ? v->rx_freq : v->tx_freq);
    unsigned step = vfo_screen_step_of(v);
    char buffer[40];
    dmr_call_t call;
    p25_call_t p25;
    nxdn_call_t nxdn;
    m17_call_t m17;
    ysf_call_t ysf;
    dstar_call_t dstar;
    mdc_rx_call_t mdc;
    mdc_rx_dtmf_t dtmf;
    tetra_result_t tetra;

    if ((v->mode == CODEPLUG_MODE_DMR) && !digit_entry_active(&entry) && frame_dmr_call(&call)) {
        snprintf(buffer, sizeof(buffer), "VFO %c", (vfo_screen_current() == 0) ? 'A' : 'B');
        qso_panel_draw(&call, buffer, power_text(v));
        return;
    }
    if ((v->mode == CODEPLUG_MODE_P25) && !digit_entry_active(&entry) && frame_p25_call(&p25) && p25.src_known) {
        snprintf(buffer, sizeof(buffer), "VFO %c", (vfo_screen_current() == 0) ? 'A' : 'B');
        qso_panel_draw_p25(&p25, buffer, power_text(v));
        return;
    }
    if ((v->mode == CODEPLUG_MODE_NXDN) && !digit_entry_active(&entry) && frame_nxdn_call(&nxdn) && (nxdn.src != 0)) {
        snprintf(buffer, sizeof(buffer), "VFO %c", (vfo_screen_current() == 0) ? 'A' : 'B');
        qso_panel_draw_nxdn(&nxdn, buffer, power_text(v));
        return;
    }
    if ((v->mode == CODEPLUG_MODE_M17) && !digit_entry_active(&entry) && frame_m17_call(&m17) && m17.src[0]) {
        snprintf(buffer, sizeof(buffer), "VFO %c", (vfo_screen_current() == 0) ? 'A' : 'B');
        qso_panel_draw_m17(&m17, buffer, power_text(v));
        return;
    }
    if ((v->mode == CODEPLUG_MODE_YSF) && !digit_entry_active(&entry) && frame_ysf_call(&ysf)) {
        snprintf(buffer, sizeof(buffer), "VFO %c", (vfo_screen_current() == 0) ? 'A' : 'B');
        qso_panel_draw_ysf(&ysf, buffer, power_text(v));
        return;
    }
    if ((v->mode == CODEPLUG_MODE_DSTAR) && !digit_entry_active(&entry) && frame_dstar_call(&dstar)) {
        snprintf(buffer, sizeof(buffer), "VFO %c", (vfo_screen_current() == 0) ? 'A' : 'B');
        qso_panel_draw_dstar(&dstar, buffer, power_text(v));
        return;
    }
    if ((v->mode == CODEPLUG_MODE_TETRA) && !digit_entry_active(&entry) && frame_tetra_cell(&tetra)) {
        snprintf(buffer, sizeof(buffer), "VFO %c", (vfo_screen_current() == 0) ? 'A' : 'B');
        qso_panel_draw_tetra(&tetra, buffer);
        return;
    }
    if ((v->mode == CODEPLUG_MODE_FM) && !digit_entry_active(&entry) && frame_mdc_call(&mdc)) {
        snprintf(buffer, sizeof(buffer), "VFO %c", (vfo_screen_current() == 0) ? 'A' : 'B');
        qso_panel_draw_mdc(&mdc, (v->flag4 & FLAG4_BANDWIDTH_25K) != 0, buffer, power_text(v));
        return;
    }
    if ((v->mode == CODEPLUG_MODE_FM) && !digit_entry_active(&entry) && frame_dtmf(&dtmf)) {
        snprintf(buffer, sizeof(buffer), "VFO %c", (vfo_screen_current() == 0) ? 'A' : 'B');
        qso_panel_draw_dtmf(dtmf.symbols, (v->flag4 & FLAG4_BANDWIDTH_25K) != 0, buffer, power_text(v));
        return;
    }
    draw_status_bar(v);
    if (scan_card_shown(&scan)) {
        draw_scan_page(v);
        return;
    }

    // Which VFO, the step: the page's header line (card.c)
    char step_text[24];

    snprintf(buffer, sizeof(buffer), "VFO %c", (vfo_screen_current() == 0) ? 'A' : 'B');
    snprintf(step_text, sizeof(step_text), "%s %u.%uk", text(TEXT_STEPFREQ), step / 100, (step % 100) / 10);
    if (scan_card_shown(&scan) && (scan_skipped_frequencies.count + scan_skip_count())) {
        // nuisance delete: how many are left out, instead of the step while scanning
        snprintf(step_text, sizeof(step_text), "%s %u", text(TEXT_SCAN_SKIPPED),
                 (unsigned)(scan_skipped_frequencies.count + scan_skip_count()));
    }
    header_line_draw(HEADER_LINE_Y, buffer, step_text);

    // The receive and the transmit frequencies, as large; the one the keys change white, its step digit underlined. While
    // scanning (and stopped on a signal), the scan's card with its range instead of the transmit one.
    draw_frequency(RX_CARD_Y, false, rx, step);
    if (scan_card_shown(&scan)) {
        uint32_t low;
        uint32_t high;
        scan_card_t card;
        char title[32];

        char low_text[12];
        char high_text[12];

        scan_range(&low, &high);
        format_mhz_short(low, low_text, sizeof(low_text)); // short: room for it beside the card's title (#528)
        format_mhz_short(high, high_text, sizeof(high_text));
        snprintf(buffer, sizeof(buffer), "%s - %s", low_text, high_text);
        scan_card_fill(&scan, &card, title, sizeof(title));
        card.right = buffer;
        scan_card_draw(TX_CARD_Y, FREQ_CARD_H, &card);
    } else {
        draw_frequency(TX_CARD_Y, true, tx, step);
    }

    // A row of chips: the TG or contact transmitted to and the mode's code (DMR, P25, NXDN, M17, YSF, D-STAR); the tone
    // and the squelch (FM, AM, SSB), or the monitor (#313) in its place. On a second line when they don't fit one
    // (chip_row_draw(), #551): there is room for it above the S meter
    char code[24];
    chip_row_t chips = {0};
    bool pc = ((target.id >> 24) == TX_TARGET_PC_FLAG);

    if ((v->mode == CODEPLUG_MODE_DMR) || (v->mode == CODEPLUG_MODE_NXDN) || (v->mode == CODEPLUG_MODE_P25)) {
        if (target.id != 0) {
            chip_row_add(&chips, (pc ? ICONS_CONTACT : ICONS_TALKGROUP), target.name, THEME_COLOUR_ACCENT, true);
        }
        if (v->mode == CODEPLUG_MODE_NXDN) {
            snprintf(code, sizeof(code), "RAN %u", (unsigned)codeplug_nxdn_ran(v));
            chip_row_add(&chips, ICONS_COUNT, code, THEME_COLOUR_TEXT_DIM, false);
        } else if (v->mode == CODEPLUG_MODE_P25) {
            char nac[12];

            codeplug_text_nac(p25_radio_shown_nac(codeplug_p25_nac(v)), nac, sizeof(nac));
            // "CC": trunk following, the control channel heard (p25_radio_control_heard()); "HOLD": a talk group held
            snprintf(code, sizeof(code), "%s%s",
                     (p25_radio_held_group() != 0) ? "HOLD  " : (p25_radio_control_heard() ? "CC  " : ""), nac);
            chip_row_add(&chips, ICONS_COUNT, code, THEME_COLOUR_TEXT_DIM, false);
        }
    } else if ((v->mode == CODEPLUG_MODE_M17) || (v->mode == CODEPLUG_MODE_YSF) || (v->mode == CODEPLUG_MODE_DSTAR)) {
        // to ALL (m17_radio.h, ysf_radio.h, dstar_radio.h), the CAN or the DG-ID beside
        chip_row_add(&chips, ICONS_TALKGROUP, text(TEXT_ALL), THEME_COLOUR_ACCENT, true);
        if (v->mode == CODEPLUG_MODE_M17) {
            snprintf(code, sizeof(code), "CAN %u", (unsigned)codeplug_m17_can(v));
            chip_row_add(&chips, ICONS_COUNT, code, THEME_COLOUR_TEXT_DIM, false);
        } else if (v->mode == CODEPLUG_MODE_YSF) {
            snprintf(code, sizeof(code), "DG-ID %u", (unsigned)codeplug_ysf_dgid(v));
            chip_row_add(&chips, ICONS_COUNT, code, THEME_COLOUR_TEXT_DIM, false);
        } else {
            chip_row_add(&chips, ICONS_COUNT, dstar_radio_your(), THEME_COLOUR_TEXT_DIM, false); // YOUR as sent
        }
    } else if (v->mode == CODEPLUG_MODE_TETRA) {
        // receive only: no cell followed yet (the cell's panel once there is, qso_panel_draw_tetra())
        chip_row_add(&chips, ICONS_COUNT, text(TEXT_TETRA_SEARCHING), THEME_COLOUR_TEXT_DIM, false);
    } else {
        uint16_t tone = ((v->rx_tone != CODEPLUG_CSS_NONE) ? v->rx_tone : v->tx_tone);
        int sql = (v->sql != 0) ? v->sql : settings.squelch_defaults[radio_band_of(v->rx_freq)];

        if (tone != CODEPLUG_CSS_NONE) {
            tones_format(tone, buffer, sizeof(buffer));
            chip_row_add(&chips, ICONS_TONE, buffer, THEME_COLOUR_ACCENT, true);
        }
        if (radio_monitoring_channel(v)) {
            chip_row_add(&chips, ICONS_SOUND, text(TEXT_KEY_MONITOR), THEME_COLOUR_WARNING, true);
        } else {
            snprintf(code, sizeof(code), "%d%%", (sql - SQUELCH_MIN) * SQUELCH_PERCENT_STEP);
            chip_row_add(&chips, ICONS_SQUELCH, code, THEME_COLOUR_TEXT_DIM, false);
        }
    }
    chip_row_draw(&chips, WIDGET_SAFE, TONE_Y, FB_WIDTH - (2 * WIDGET_SAFE), &font_roboto17);
    // the own GPS position (Display options, #681) on the chips' second line: when they fit one
    if (extra_option(EXTRA_OPTION_OWN_POSITION) &&
        (chip_row_lines(&chips, &font_roboto17, FB_WIDTH - (2 * WIDGET_SAFE)) <= 1)) {
        own_position_draw(TONE_Y + CHIP_ROW_PITCH, OWN_POSITION_ROW_H, &font_roboto20);
    }

    if (digit_entry_active(&entry)) {
        bars_draw_keys(text(TEXT_UI_OK), text(TEXT_UI_DELETE));
        return;
    }

    s_meter_data_t meter = {.compact = true, .active = true};

    vfo_screen_signal(&meter);
    s_meter_draw(S_METER_Y, &meter);
    draw_mode_bar(v);
}

// The bottom bar: the mode, the power, the bandwidth or DMR's timeslot and colour code
static void draw_mode_bar(const codeplug_channel_t *v)
{
    bars_mode_t bottom = {0};

    bottom.mode = codeplug_mode_name(v->mode);
    bottom.item1 = power_text(v);
    bottom.item2 = ((v->mode == CODEPLUG_MODE_FM) && (v->flag4 & FLAG4_BANDWIDTH_25K)) ? "25K" : "12.5K";
    static char ts_cc[16];
    if (v->mode == CODEPLUG_MODE_DMR) { // the timeslot and the colour code (DMR's bandwidth is always 12.5K)
        snprintf(ts_cc, sizeof(ts_cc), "TS%d  CC%d", target.timeslot, codeplug_colour_code(v));
        bottom.item2 = NULL;
        bottom.right = ts_cc; // right aligned
    }
    if (v->mode == CODEPLUG_MODE_NXDN) {
        bottom.item2 = codeplug_channel_nxdn96(v) ? "12.5K" : "6.25K"; // NXDN96, NXDN48
    }
    if (codeplug_mode_is_ssb(v->mode)) {
        bottom.item2 = "3K";
    }
    if (v->mode == CODEPLUG_MODE_TETRA) {
        bottom.item2 = "25K"; // a TETRA carrier
    }
    bars_draw_mode(&bottom);
}

const ui_screen_t vfo_screen = {
    .enter = enter,
    .leave = leave,
    .handle = handle,
    .draw = draw,
    .channel = radio_channel,
};
