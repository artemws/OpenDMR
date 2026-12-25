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
 * OpenDMR, screen: frequency detection (#685, main menu "Freq detect"; radio.h radio_detect_start()). A transmitter
 * nearby found on any frequency: the frequency as counted, then on it the mode identification (ident_radio.c) for
 * IDENT_MS: a digital mode and what it carries (as the Identify screen), else FM, heard through the speaker, with its
 * CTCSS tone or DCS code. Its signal gone: looking again (the last one shown). Green: the frequency rounded as chosen
 * (as counted, 2.5, 6.25 or 12.5 kHz steps) and the mode into the VFO in use, then the VFO screen; back: nothing changed.
 */

#include <stdio.h>
#include <string.h>
#include "widgets.h"
#include "list_screen.h"
#include "radio.h"
#include "systime.h"
#include "codeplug.h"
#include "tones.h"
#include "vfo_screen.h"
#include "dual_watch.h"
#include "sound.h"
#include "ident_screen.h"
#include "detect_screen.h"

#define POLL_MS       100
#define IDENT_MS      1500 // no digital mode by then: FM
#define IDENT_SKIP_MS 200  // the identification's result of the channel before not taken
#define RX_ONLY       0x04 // codeplug_channel_t flag4
#define BANDWIDTH_25K 0x02
#define CHOICES       4

typedef enum { HUNTING, IDENTIFYING, DIGITAL, ANALOG } phase_t;

static const uint16_t steps[CHOICES] = {0, 250, 625, 1250}; // 10 Hz; 0: as counted
static const char *const step_names[CHOICES] = {NULL, "2.5 kHz", "6.25 kHz", "12.5 kHz"};

static struct {
    int vfo;
    codeplug_channel_t base;    // the VFO in use: its squelch and the rest
    codeplug_channel_t channel; // the radio's now
    radio_detect_t found;
    uint32_t seq; // the transmitter shown
    phase_t phase;
    uint32_t phase_ms;
    ident_result_t ident;
    bool choosing; // green: the rounding picked
    int choice;
} ds;

// A transmitter to save: the one found (still identifying: not yet), or the last one while looking again
static bool have_result(void)
{
    return (ds.found.frequency != 0) && (ds.phase != IDENTIFYING);
}

static void enter(void *arg)
{
    if (arg != NULL) {
        memset(&ds, 0, sizeof(ds));
        ds.vfo = vfo_screen_current();
        ds.base = *vfo_screen_vfo(ds.vfo);
        ds.found.tone = CODEPLUG_CSS_NONE;
    }
    radio_detect_start();
    ui_timer_start(POLL_MS);
}

static void leave(void)
{
    ui_timer_stop();
    radio_detect_stop();
}

// The radio's channel: FM to look on (anywhere: the receiver goes where it counts), the frequency found identified,
// then FM on it (heard) or the identification going on (a digital mode)
static const codeplug_channel_t *channel(void)
{
    codeplug_channel_t *c = &ds.channel;

    *c = ds.base;
    c->flag4 |= RX_ONLY;
    c->rx_tone = CODEPLUG_CSS_NONE;
    c->tx_tone = CODEPLUG_CSS_NONE;
    if ((ds.phase != HUNTING) && (ds.found.frequency != 0)) {
        c->rx_freq = ds.found.frequency;
        c->tx_freq = ds.found.frequency;
    }
    if ((ds.phase == IDENTIFYING) || (ds.phase == DIGITAL)) {
        c->mode = CODEPLUG_MODE_DMR;
        c->flag4 &= (uint8_t)~BANDWIDTH_25K;
        c->not_in_codeplug_flag |= CODEPLUG_IDENTIFY;
    } else {
        c->mode = CODEPLUG_MODE_FM;
        c->flag4 |= BANDWIDTH_25K; // wide or narrow: both heard
    }
    return c;
}

static void set_phase(phase_t phase)
{
    ds.phase = phase;
    ds.phase_ms = systime_get_ms();
}

static uint32_t rounded(int choice)
{
    uint32_t f = ds.found.frequency;
    uint32_t step = steps[choice];

    return (step == 0) ? f : (((f + (step / 2)) / step) * step);
}

// The VFO in use set to it, as the Identify screen does for a digital mode; then the VFO screen
static void save(void)
{
    codeplug_channel_t *v = vfo_screen_vfo(ds.vfo);
    uint32_t f = rounded(ds.choice);

    v->rx_freq = f;
    v->tx_freq = f;
    if (ds.ident.mode != IDENT_NONE) {
        ident_screen_apply(ds.vfo, &ds.ident); // its mode, colour code ... (marks the VFO changed)
    } else {
        uint8_t old_mode = v->mode;

        v->mode = CODEPLUG_MODE_FM;
        vfo_screen_step_mode_changed(v, old_mode);
        v->rx_tone = ds.found.tone;
        v->tx_tone = ds.found.tone;
        vfo_screen_mark_changed(ds.vfo);
        dual_watch_paths_changed();
    }
    vfo_screen_show();
}

// The detection's state, the identification's; true: something to redraw
static bool poll(void)
{
    radio_detect_t r;
    uint32_t now = systime_get_ms();
    phase_t was = ds.phase;
    bool changed;

    radio_detect_read(&r);
    changed = (r.hunting != ds.found.hunting) || (r.seq != ds.found.seq) || (r.tone != ds.found.tone);
    ds.found = r;
    if (r.hunting) {
        if (ds.phase != HUNTING) {
            set_phase(HUNTING);
        }
    } else if (r.seq != ds.seq) { // another transmitter: which mode
        ds.seq = r.seq;
        memset(&ds.ident, 0, sizeof(ds.ident));
        set_phase(IDENTIFYING);
    }
    if ((ds.phase == IDENTIFYING) || (ds.phase == DIGITAL)) {
        ident_result_t id;

        ident_radio_result(&id);
        if ((id.mode != IDENT_NONE) && ((now - ds.phase_ms) >= IDENT_SKIP_MS) &&
            ((id.seq != ds.ident.seq) || (ds.phase == IDENTIFYING))) {
            ds.ident = id;
            changed = true;
            if (ds.phase == IDENTIFYING) {
                set_phase(DIGITAL);
            }
        } else if ((ds.phase == IDENTIFYING) && ((now - ds.phase_ms) >= IDENT_MS)) {
            set_phase(ANALOG);
        }
    }
    return changed || (ds.phase != was);
}

static bool handle(const ui_event_t *ev)
{
    if (ev->type == UI_EVENT_TIMER) {
        ui_timer_start(POLL_MS);
        return poll() && !ds.choosing;
    }
    if (ds.choosing) {
        if ((ev->type == UI_EVENT_KEY_PRESS) || (ev->type == UI_EVENT_KEY_REPEAT)) {
            if (ev->key == UI_KEY_DOWN) {
                ds.choice = (ds.choice + 1) % CHOICES;
                return true;
            }
            if (ev->key == UI_KEY_UP) {
                ds.choice = (ds.choice + CHOICES - 1) % CHOICES;
                return true;
            }
            if ((ev->key == UI_KEY_GREEN) && (ev->type == UI_EVENT_KEY_PRESS)) {
                save();
                return false;
            }
            if ((ev->key == UI_KEY_RED) && (ev->type == UI_EVENT_KEY_PRESS)) {
                ds.choosing = false;
                return true;
            }
        }
        return false;
    }
    if ((ev->type == UI_EVENT_KEY_PRESS) && (ev->key == UI_KEY_GREEN)) {
        if (!have_result()) {
            ui_key_beep(SOUND_ERROR);
            return false;
        }
        ds.choosing = true;
        ds.choice = 0;
        return true;
    }
    list_handle_back(ev);
    return false;
}

static void row(int index, const char *name, const char *value, bool selected)
{
    list_view_row_t data = {.icon = ICONS_COUNT, .name = name, .value = value, .selected = selected};

    list_view_draw_row(index, &data);
}

static void format_frequency(uint32_t f, char *out, size_t size)
{
    snprintf(out, size, "%lu.%05lu", (unsigned long)(f / 100000), (unsigned long)(f % 100000));
}

static void draw_choices(void)
{
    char value[24];

    bars_draw_title(text(TEXT_CHANNELTOVFO), NULL);
    for (int i = 0; i < CHOICES; i++) {
        format_frequency(rounded(i), value, sizeof(value));
        row(i, (i == 0) ? text(TEXT_FREQ_MEASURED) : step_names[i], value, i == ds.choice);
    }
    bars_draw_keys(text(TEXT_UI_SAVE), text(TEXT_UI_BACK));
}

static void draw(void)
{
    char value[24];

    if (ds.choosing) {
        draw_choices();
        return;
    }
    bars_draw_title(text(TEXT_FREQ_DETECT), ds.found.hunting ? text(TEXT_DETECTING) : NULL);
    if (ds.found.frequency == 0) {
        row(0, text(TEXT_CAL_FREQUENCY), text(TEXT_DETECTING), false);
        bars_draw_keys(NULL, text(TEXT_UI_BACK));
        return;
    }
    format_frequency(ds.found.frequency, value, sizeof(value));
    row(0, text(TEXT_CAL_FREQUENCY), value, false);
    switch (ds.phase) {
        case IDENTIFYING:
            row(1, text(TEXT_MODE), text(TEXT_IDENTIFYING), false);
            break;
        case DIGITAL:
            row(1, text(TEXT_MODE), ident_screen_mode_name(ds.ident.mode), false);
            ident_screen_draw_values(2, &ds.ident);
            break;
        default: // FM, or the last one found while looking again
            if (ds.ident.mode != IDENT_NONE) {
                row(1, text(TEXT_MODE), ident_screen_mode_name(ds.ident.mode), false);
                ident_screen_draw_values(2, &ds.ident);
                break;
            }
            row(1, text(TEXT_MODE), "FM", false);
            if (ds.found.tone == CODEPLUG_CSS_NONE) {
                snprintf(value, sizeof(value), "%s", text(TEXT_NONE));
            } else {
                tones_format(ds.found.tone, value, sizeof(value));
            }
            row(2, text(TEXT_UI_TONE), value, false);
            break;
    }
    bars_draw_keys(have_result() ? text(TEXT_UI_SAVE) : NULL, text(TEXT_UI_BACK));
}

const ui_screen_t detect_screen = {
    .enter = enter,
    .leave = leave,
    .handle = handle,
    .draw = draw,
    .channel = channel,
};
