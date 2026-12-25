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
 * OpenDMR: the scan of the channel and VFO screens (scan.h). From uiChannelMode.c / uiVFOMode.c of the main
 * firmware: scanStart() (the dwell time), scanning() (the pauses), the keys of handleEvent() while scanning.
 */

#include <stdio.h>
#include <string.h>
#include "settings.h"
#include "systime.h"
#include "radio.h"
#include "dmr.h"
#include "p25_radio.h"
#include "nxdn_radio.h"
#include "m17_radio.h"
#include "ysf_radio.h"
#include "dstar_radio.h"
#include "codeplug.h"
#include "scan.h"
#include "custom_data.h"
#include "dual_watch.h"
#include "text.h"
#include "extra_options.h"

#define SETTLE_MS       30   // after a change, before the carrier is believed (SCAN_FREQ_CHANGE_SETTLING_INTERVAL)
#define SHORT_PAUSE_MS  500  // a carrier: time for the tone or the audio (SCAN_SHORT_PAUSE_TIME)
// DMR sync (or a P25 data unit): time for the audio. The main firmware waits (1 superframe + 1 timeslot) x 4 = 1560 ms;
// joining a DMR call already going on (as a scan does), the audio came 0.6 to 1.9 s after the retune (measured)
#define SYNC_PAUSE_MS   2000 // 0.9: less dead time when the scan lands on an ongoing DMR call (still above the
                             // measured 0.6 - 1.9 s until its audio; 1500 ms missed calls that start late)
#define TIMESLOT_MS     30
// DMR and P25: a step long enough to see a transmission without a repeater in the signal strength (on 27.5 ms of
// every 60: radio_scan_peak() reads every few ms), then up to SIGNAL_WAIT_MS where it rose SIGNAL_RISE over the noise
// floor: the HR_C7000 found the DMR sync 100 to 300 ms after the retune (measured, 50 mW a metre away)
#define DIGITAL_STEP_MS 50
#define SIGNAL_WAIT_MS  400
// D-STAR joined late: its frames confirmed by the next data sync (every 420 ms) after the one that found them
#define DSTAR_WAIT_MS   900
#define STAR_HOLD_MS    5000 // * held on a paused one: it stays there until the release or the long press
#define SIGNAL_RISE     8    // raw steps (about dB): the floor moved 76 - 82 from one frequency to another
#define FLOOR_WEIGHT    8    // the floor: a moving average of the steps without a signal

enum { MODE_HOLD, MODE_PAUSE, MODE_STOP }; // settings.scan_mode_pause
enum { STATE_SCANNING, STATE_SHORT_PAUSED, STATE_PAUSED, STATE_HELD }; // held: UP / DOWN paused it there

scan_kind_t scan_kind_of(int mode)
{
    switch (mode) {
        case CODEPLUG_MODE_DMR:
            return SCAN_DMR;
        case CODEPLUG_MODE_P25:
            return SCAN_P25;
        case CODEPLUG_MODE_NXDN:
            return SCAN_NXDN;
        case CODEPLUG_MODE_M17:
            return SCAN_M17;
        case CODEPLUG_MODE_YSF:
            return SCAN_YSF;
        case CODEPLUG_MODE_DSTAR:
            return SCAN_DSTAR;
        default:
            return SCAN_ANALOG; // FM, AM, SSB (a carrier); TETRA too
    }
}

uint32_t scan_dwell_ms(scan_kind_t kind)
{
    uint32_t step = TIMESLOT_MS + (settings.scan_step_time * TIMESLOT_MS);

    if (kind == SCAN_ANALOG) {
        return step;
    }
    return (step < DIGITAL_STEP_MS) ? DIGITAL_STEP_MS : step;
}

#define THRESHOLD_STEP 2 // dB

static int threshold = 1; // dBm, 0: none; 1: not read from our options yet

int scan_threshold(void)
{
    if (threshold == 1) {
        threshold = extra_options_scan_threshold();
        if ((threshold != 0) && ((threshold < SCAN_THRESHOLD_LOW) || (threshold > SCAN_THRESHOLD_HIGH))) {
            threshold = 0;
        }
    }
    return threshold;
}

void scan_threshold_step(int direction)
{
    int now = scan_threshold();

    if (now == 0) {
        now = (direction > 0) ? SCAN_THRESHOLD_LOW : 0;
    } else {
        now += direction * THRESHOLD_STEP;
        now = (now < SCAN_THRESHOLD_LOW) ? 0 : ((now > SCAN_THRESHOLD_HIGH) ? SCAN_THRESHOLD_HIGH : now);
    }
    threshold = now;
}

// The signal where the scan is now, dBm: DMR / P25 the peak of the step (read every few ms), else the last reading
static int signal_dbm(void)
{
    uint16_t samples;
    uint8_t peak = radio_scan_peak(&samples);
    uint8_t signal = (samples > 0) ? peak : radio_signal_raw();

    return (int)signal - ((radio_band_of(radio_rx_frequency()) == 2) ? 167 : 177); // radio.h radio_signal()
}

static bool strong_enough(void)
{
    return (scan_threshold() == 0) || (signal_dbm() >= scan_threshold());
}

static bool found(const scan_t *scan, scan_kind_t kind, uint32_t now)
{
    if (scan->threshold && !strong_enough()) {
        return false;
    }
    switch (kind) {
        case SCAN_DMR:
            return dmr_has_sync();
        case SCAN_P25:
            return p25_radio_heard_within(now - scan->step_ms);
        case SCAN_NXDN:
            return nxdn_radio_heard_within(now - scan->step_ms);
        case SCAN_M17: // #723: these had the FM chip's carrier, which a digital channel never gives
            return m17_radio_heard_within(now - scan->step_ms);
        case SCAN_YSF:
            return ysf_radio_heard_within(now - scan->step_ms);
        case SCAN_DSTAR:
            return dstar_radio_heard_within(now - scan->step_ms);
        default:
            return radio_has_carrier();
    }
}

// A digital channel while the step runs: the signal over the floor keeps the step for its sync
static void signal_check(scan_t *scan, scan_kind_t kind)
{
    uint16_t samples;
    uint8_t peak = radio_scan_peak(&samples);

    if (!scan->waiting && (samples > 0) && (scan->floor != 0) && (peak >= (scan->floor + SIGNAL_RISE))) {
        scan->waiting = true;
        scan->due_ms = scan->step_ms + ((kind == SCAN_DSTAR) ? DSTAR_WAIT_MS : SIGNAL_WAIT_MS);
    }
}

// DMR / P25 moving on from a step without a signal: its peak into the floor. A step kept for a signal that gave no sync
// is noise too (#387): left out, a floor that fell under the noise (the receiver desensed by a strong transmitter
// nearby, drift) never came back, and every step waited SIGNAL_WAIT_MS (the scan 8 times slower)
static void floor_update(scan_t *scan)
{
    uint16_t samples;
    uint8_t peak = radio_scan_peak(&samples);

    if (samples == 0) {
        return;
    }
    scan->floor = (scan->floor == 0)
                      ? peak
                      : (uint8_t)((((uint32_t)scan->floor * (FLOOR_WEIGHT - 1)) + peak + (FLOOR_WEIGHT / 2)) /
                                  FLOOR_WEIGHT);
}

void scan_moved(scan_t *scan, uint32_t dwell_ms)
{
    scan->state = STATE_SCANNING;
    scan->step_ms = systime_get_ms();
    scan->dwell_ms = dwell_ms;
    scan->due_ms = scan->step_ms + dwell_ms;
    scan->waiting = false;
}

void scan_start(scan_t *scan, uint32_t dwell_ms, int direction)
{
    scan->active = true;
    scan->direction = (int8_t)((direction < 0) ? -1 : 1);
    scan->swallow_key = UI_KEY_COUNT;
    scan->floor = 0;
    scan->star_held = false;
    scan->move_now = false;
    scan->stopped = false;
    scan_moved(scan, dwell_ms);
    radio_set_scanning(true);
    ui_timer_start(SCAN_TICK_MS);
}

bool scan_on_signal(const scan_t *scan)
{
    return scan->active && (scan->state != STATE_SCANNING);
}

void scan_stop(scan_t *scan)
{
    if (scan->active) {
        radio_set_scanning(false);
        scan->active = false;
        dual_watch_scan_ended(); // a dual watch paused by it: back
    }
    if (threshold != 1) {
        extra_options_set_scan_threshold(threshold); // written only when it changed
    }
    scan->active = false;
    scan->star_held = false;
    scan->stopped = false;
}

static int8_t on_boot = -1; // -1: the setting not read yet

// A screen pushed over the home screen (boot splash, PIN, lock, FM radio) stops the timer started here; the home
// screen's enter() on its return starts it again, so the scan begins only where it is seen
void scan_on_boot_enter(bool covered)
{
    if (on_boot < 0) {
        on_boot = (settings_valid() && (settings.bitfield_options & SETTINGS_BIT_SCAN_ON_BOOT)) ? 1 : 0;
    }
    if (covered) {
        on_boot = 0;
    } else if (on_boot > 0) {
        ui_timer_start(SCAN_TICK_MS);
    }
}

bool scan_on_boot_take(void)
{
    if (on_boot <= 0) {
        return false;
    }
    on_boot = 0;
    return true;
}

// A press, not a release: the release of the key that closed the PIN or boot screen comes to the home screen
void scan_on_boot_input(const ui_event_t *ev)
{
    if ((ev->type == UI_EVENT_KEY_PRESS) || (ev->type == UI_EVENT_ROTARY)) {
        on_boot = 0;
    }
}

void scan_on_boot_cancel(void)
{
    on_boot = 0;
}

bool scan_tick(scan_t *scan, scan_kind_t kind)
{
    uint32_t now = systime_get_ms();
    bool digital = (kind != SCAN_ANALOG);

    if (!scan->active) {
        return false;
    }
    if (scan->move_now) { // locked out with *: away from its signal now
        scan->move_now = false;
        scan->state = STATE_SCANNING;
        return true;
    }
    if (scan->state == STATE_HELD) { // until UP / DOWN or the knob again
        return false;
    }
    if (digital && (scan->state == STATE_SCANNING)) {
        signal_check(scan, kind);
    }
    if ((scan->state == STATE_SCANNING) && ((now - scan->step_ms) >= SETTLE_MS) && found(scan, kind, now)) {
        scan->state = STATE_SHORT_PAUSED;
        scan->due_ms = now + (digital ? SYNC_PAUSE_MS : SHORT_PAUSE_MS);
    }
    if ((scan->state == STATE_SHORT_PAUSED) ||
        ((scan->state == STATE_PAUSED) && (settings.scan_mode_pause == MODE_HOLD))) {
        if (radio_audio_heard()) {
            if (settings.scan_mode_pause == MODE_STOP) {
                scan_stop(scan);
                scan->stopped = true; // its card stays: UP / DOWN / the knob scan again
                return false;
            }
            scan->due_ms = now + (settings.scan_delay * 1000U);
            scan->state = STATE_PAUSED;
        }
    }
    if ((int32_t)(now - scan->due_ms) < 0) {
        return false;
    }
    if (digital && (scan->state == STATE_SCANNING)) {
        floor_update(scan);
    }
    return true;
}

scan_key_t scan_key(scan_t *scan, const ui_event_t *ev)
{
    // * on a paused one: short (its release) leaves it out until power off, long for good
    if (scan->star_held && (ev->key == UI_KEY_STAR)) {
        if ((ev->type == UI_EVENT_KEY_LONG) || (ev->type == UI_EVENT_KEY_RELEASE)) {
            bool held = (ev->type == UI_EVENT_KEY_LONG);

            scan->star_held = false;
            scan->swallow_key = (held ? UI_KEY_STAR : UI_KEY_COUNT); // the release after a long press
            scan->move_now = true;
            return (held ? SCAN_KEY_SKIP_SAVED : SCAN_KEY_SKIP);
        }
        return SCAN_KEY_USED;
    }
    if ((scan->swallow_key != UI_KEY_COUNT) && (ev->key == scan->swallow_key)) {
        if (ev->type == UI_EVENT_KEY_RELEASE) {
            scan->swallow_key = UI_KEY_COUNT;
        }
        return SCAN_KEY_USED;
    }
    if ((ev->key == UI_KEY_SK1) || (ev->key == UI_KEY_SK2)) {
        return SCAN_KEY_NONE;
    }
    if (!scan->active) {
        if (scan->stopped && (ev->type == UI_EVENT_KEY_PRESS)) {
            scan->stopped = false;
            if (((ev->key == UI_KEY_UP) || (ev->key == UI_KEY_DOWN)) && (ev->modifiers == 0)) {
                scan->direction = (int8_t)((ev->key == UI_KEY_UP) ? 1 : -1);
                return SCAN_KEY_AGAIN; // its repeats and release: the "keys that started it" of the new scan
            }
        }
        return SCAN_KEY_NONE;
    }
    if (ev->type != UI_EVENT_KEY_PRESS) {
        return (ev->key == UI_KEY_PTT) ? SCAN_KEY_NONE : SCAN_KEY_USED; // the keys that started it
    }
    if (ev->key == UI_KEY_PTT) {
        scan_stop(scan);
        return SCAN_KEY_NONE; // and transmits
    }
    scan->swallow_key = ev->key;
    if ((ev->key == UI_KEY_STAR) && (scan->state != STATE_SCANNING)) { // on a signal (waiting for its audio too)
        scan->star_held = true;
        scan->swallow_key = UI_KEY_COUNT;
        scan->due_ms = systime_get_ms() + STAR_HOLD_MS; // it stays there while * is held
        return SCAN_KEY_USED;
    }
    if (((ev->key == UI_KEY_UP) || (ev->key == UI_KEY_DOWN)) && (ev->modifiers == 0)) {
        if (scan->state == STATE_SCANNING) {
            scan->state = STATE_HELD; // paused here: the next UP / DOWN goes on
            return SCAN_KEY_USED;
        }
        scan->direction = (int8_t)((ev->key == UI_KEY_UP) ? 1 : -1);
        scan->move_now = true; // off a signal too (Hold would keep it there)
        return SCAN_KEY_USED;
    }
    scan_stop(scan);
    return SCAN_KEY_STOPPED;
}

scan_key_t scan_rotary(scan_t *scan, int steps)
{
    int8_t direction = (int8_t)((steps < 0) ? -1 : 1);

    if (scan->active) {
        scan->direction = direction;
        scan->move_now = true;
        return SCAN_KEY_USED;
    }
    if (scan->stopped) {
        scan->stopped = false;
        scan->direction = direction;
        return SCAN_KEY_AGAIN;
    }
    return SCAN_KEY_NONE;
}

/* The scan card */

enum { VIEW_NONE, VIEW_SCANNING_UP, VIEW_SCANNING_DOWN, VIEW_SIGNAL, VIEW_PAUSED, VIEW_STOPPED, VIEW_HELD };

// What the card shows: VIEW_x, and the seconds left of a pause (*left_ms: its milliseconds)
static int view_of(const scan_t *scan, uint32_t *left_ms)
{
    *left_ms = 0;
    if (!scan->active) {
        return scan->stopped ? VIEW_STOPPED : VIEW_NONE;
    }
    if (scan->state == STATE_SCANNING) {
        return (scan->direction > 0) ? VIEW_SCANNING_UP : VIEW_SCANNING_DOWN;
    }
    if (scan->state == STATE_HELD) {
        return VIEW_HELD;
    }
    // a pause counting down: pause mode, or hold mode once the audio went
    if ((scan->state == STATE_PAUSED) && !((settings.scan_mode_pause == MODE_HOLD) && radio_audio_heard())) {
        int32_t left = (int32_t)(scan->due_ms - systime_get_ms());

        *left_ms = (left > 0) ? (uint32_t)left : 0;
        return VIEW_PAUSED;
    }
    return VIEW_SIGNAL;
}

bool scan_card_shown(const scan_t *scan)
{
    return scan->active || scan->stopped;
}

void scan_card_fill(const scan_t *scan, scan_card_t *card, char *title, size_t size)
{
    uint32_t left_ms;
    int view = view_of(scan, &left_ms);
    uint32_t pause_ms = settings.scan_delay * 1000U;

    memset(card, 0, sizeof(*card));
    card->title = title;
    card->bar = -1;
    switch (view) {
        case VIEW_SCANNING_UP:
        case VIEW_SCANNING_DOWN:
            card->colour = THEME_COLOUR_WARNING;
            card->arrow = (int8_t)((view == VIEW_SCANNING_UP) ? 1 : -1);
            snprintf(title, size, "%s", text(TEXT_SCAN_SCANNING));
            card->hint = text(TEXT_SCAN_HINT_SCANNING);
            break;
        case VIEW_PAUSED:
            card->colour = THEME_COLOUR_RX;
            snprintf(title, size, "%s %lu s", text(TEXT_SCAN_PAUSED), (unsigned long)((left_ms + 999) / 1000));
            card->hint = text(TEXT_SCAN_HINT_SIGNAL);
            card->bar = (int16_t)((pause_ms > 0) ? (((left_ms > pause_ms) ? pause_ms : left_ms) * 1000U / pause_ms)
                                                 : -1);
            break;
        case VIEW_HELD:
            card->colour = THEME_COLOUR_ACCENT;
            snprintf(title, size, "%s", text(TEXT_SCAN_PAUSED));
            card->hint = text(TEXT_SCAN_HINT_SIGNAL);
            break;
        case VIEW_SIGNAL:
            card->colour = THEME_COLOUR_RX;
            snprintf(title, size, "%s", text(TEXT_SCAN_SIGNAL));
            card->hint = text(TEXT_SCAN_HINT_SIGNAL);
            break;
        default:
            card->colour = THEME_COLOUR_TEXT_LABEL;
            snprintf(title, size, "%s", text(TEXT_SCAN_STOPPED));
            card->hint = text(TEXT_SCAN_HINT_STOPPED);
            break;
    }
}

bool scan_view_changed(scan_t *scan)
{
    uint32_t left_ms;
    int view = view_of(scan, &left_ms);
    uint32_t seconds = (left_ms + 999) / 1000;
    uint8_t code = (uint8_t)((view * 32) + ((seconds > 31) ? 31 : seconds));

    if (code == scan->view) {
        return false;
    }
    scan->view = code;
    return true;
}

/* Nuisance delete */

scan_skipped_t scan_skipped_channels;
scan_skipped_t scan_skipped_frequencies;

bool scan_skipped_has(const scan_skipped_t *skipped, uint32_t value)
{
    for (int i = 0; i < skipped->count; i++) {
        if (skipped->item[i] == value) {
            return true;
        }
    }
    return false;
}

void scan_skipped_remove(scan_skipped_t *skipped, int index)
{
    if ((index >= 0) && (index < skipped->count)) {
        for (int i = index + 1; i < skipped->count; i++) {
            skipped->item[i - 1] = skipped->item[i];
        }
        skipped->count--;
    }
}

bool scan_skipped_add(scan_skipped_t *skipped, uint32_t value)
{
    if (scan_skipped_has(skipped, value)) {
        return true;
    }
    if (skipped->count >= SCAN_SKIPPED_MAX) {
        return false;
    }
    skipped->item[skipped->count++] = value;
    return true;
}

/* Skipped for good: VFO frequencies (the channels have their skip flags in the codeplug) */


typedef struct {
    uint32_t count;
    uint32_t frequency[SCAN_SKIP_MAX];
} skip_list_t;

static skip_list_t skip_list;
static bool skip_list_loaded = false;

static void load_skip_list(void)
{
    if (!skip_list_loaded) {
        if (!custom_data_read(CUSTOM_DATA_TYPE_SKIP_LIST, (uint8_t *)&skip_list, sizeof(skip_list)) ||
            (skip_list.count > SCAN_SKIP_MAX)) {
            skip_list.count = 0;
        }
        skip_list_loaded = true;
    }
}

bool scan_skip_has(uint32_t frequency)
{
    load_skip_list();
    for (uint32_t i = 0; i < skip_list.count; i++) {
        if (skip_list.frequency[i] == frequency) {
            return true;
        }
    }
    return false;
}

// Written first: the list in RAM changes only when the write succeeds
static bool store_skip_list(const skip_list_t *next)
{
    if (!custom_data_write(CUSTOM_DATA_TYPE_SKIP_LIST, (const uint8_t *)next, sizeof(*next))) {
        return false;
    }
    skip_list = *next;
    return true;
}

bool scan_skip_add(uint32_t frequency)
{
    if (scan_skip_has(frequency)) {
        return true;
    }
    if (skip_list.count >= SCAN_SKIP_MAX) {
        return false;
    }
    skip_list_t next = skip_list;

    next.frequency[next.count++] = frequency;
    return store_skip_list(&next);
}

int scan_skip_count(void)
{
    load_skip_list();
    return (int)skip_list.count;
}

uint32_t scan_skip_frequency(int index)
{
    load_skip_list();
    return ((index >= 0) && ((uint32_t)index < skip_list.count)) ? skip_list.frequency[index] : 0;
}

bool scan_skip_remove(int index)
{
    load_skip_list();
    if ((index < 0) || ((uint32_t)index >= skip_list.count)) {
        return true;
    }
    skip_list_t next = skip_list;

    for (uint32_t i = (uint32_t)index + 1; i < next.count; i++) {
        next.frequency[i - 1] = next.frequency[i];
    }
    next.frequency[--next.count] = 0;
    return store_skip_list(&next);
}

bool scan_skip_clear(void)
{
    skip_list_t none = {0};

    load_skip_list();
    return (skip_list.count == 0) || store_skip_list(&none);
}
