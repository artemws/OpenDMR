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
 * OpenDMR, screen: the mode identification (#573, ident_screen.h). The VFO in use received as a DMR channel marked
 * CODEPLUG_IDENTIFY, receive only: radio_rx.c runs the identification receiver (ident_radio.c) instead of DMR's, the
 * demodulators of all the digital modes on the same recording. Shown: the frequency, the mode found and what it
 * carries (DMR's colour code and timeslot, P25's NAC, NXDN's RAN, YSF's DG-ID, M17's CAN; encrypted), or "no digital
 * signal" while nothing is found. Green: the VFO set to it; back: the VFO as before.
 */

#include <stdio.h>
#include <string.h>
#include "widgets.h"
#include "list_screen.h"
#include "radio.h"
#include "systime.h"
#include "codeplug.h"
#include "tx_target.h"
#include "vfo_screen.h"
#include "dual_watch.h"
#include "sound.h"
#include "ident_radio.h"
#include "ident_screen.h"

#define POLL_MS       100
#define NOTHING_MS    3000 // nothing found by then: "no digital signal" (still looking)
#define RX_ONLY       0x04 // codeplug_channel_t flag4
#define FLAG2_TS2     0x40
#define BANDWIDTH_25K 0x02

static struct {
    int vfo;
    codeplug_channel_t channel; // the VFO received as DMR, marked to identify, receive only
    ident_result_t found;
    uint32_t started;
} id;

void ident_screen_open(void)
{
    if (!vfo_screen_is_home()) {
        ui_key_beep(SOUND_ERROR);
        return;
    }
    ui_push(&ident_screen, (void *)1);
}

static void enter(void *arg)
{
    if (arg != NULL) {
        id.vfo = vfo_screen_current();
        id.channel = *vfo_screen_vfo(id.vfo);
        id.channel.mode = CODEPLUG_MODE_DMR;
        id.channel.flag4 = (uint8_t)((id.channel.flag4 | RX_ONLY) & ~BANDWIDTH_25K);
        id.channel.rx_tone = CODEPLUG_CSS_NONE;
        id.channel.tx_tone = CODEPLUG_CSS_NONE;
        id.channel.not_in_codeplug_flag |= CODEPLUG_IDENTIFY;
        memset(&id.found, 0, sizeof(id.found));
        id.started = systime_get_ms();
    }
    ui_timer_start(POLL_MS);
}

static void leave(void)
{
    ui_timer_stop();
}

static const codeplug_channel_t *channel(void)
{
    return &id.channel;
}

const char *ident_screen_mode_name(int mode)
{
    switch (mode) {
        case IDENT_DMR:
            return "DMR";
        case IDENT_P25:
            return "P25";
        case IDENT_YSF:
            return "C4FM";
        case IDENT_NXDN48:
            return "NXDN48";
        case IDENT_NXDN96:
            return "NXDN96";
        case IDENT_DSTAR:
            return "D-STAR";
        case IDENT_M17:
            return "M17";
        default:
            return NULL;
    }
}

// A VFO set to the mode found, as the channel details would (channel_details.c change())
void ident_screen_apply(int vfo, const ident_result_t *f)
{
    codeplug_channel_t *v = vfo_screen_vfo(vfo);
    uint8_t old_mode = v->mode;

    switch (f->mode) {
        case IDENT_DMR:
            v->mode = CODEPLUG_MODE_DMR;
            v->tx_colour = (uint8_t)f->value;
            if (f->timeslot != 0) {
                v->flag2 = (uint8_t)((f->timeslot == 2) ? (v->flag2 | FLAG2_TS2) : (v->flag2 & ~FLAG2_TS2));
            }
            break;
        case IDENT_P25:
            v->mode = CODEPLUG_MODE_P25;
            codeplug_set_p25_nac(v, (uint16_t)f->value);
            break;
        case IDENT_NXDN48:
        case IDENT_NXDN96:
            v->mode = CODEPLUG_MODE_NXDN;
            codeplug_set_nxdn_ran(v, (uint8_t)f->value);
            v->flag3 = (uint8_t)((f->mode == IDENT_NXDN96) ? (v->flag3 | CODEPLUG_FLAG3_NXDN96)
                                                           : (v->flag3 & ~CODEPLUG_FLAG3_NXDN96));
            break;
        case IDENT_YSF:
            v->mode = CODEPLUG_MODE_YSF;
            codeplug_set_ysf_dgid(v, (uint8_t)f->value);
            break;
        case IDENT_DSTAR:
            v->mode = CODEPLUG_MODE_DSTAR;
            break;
        case IDENT_M17:
            v->mode = CODEPLUG_MODE_M17;
            codeplug_set_m17_can(v, (uint8_t)((f->value >= 0) ? f->value : codeplug_m17_can(v)));
            break;
        default:
            return;
    }
    vfo_screen_step_mode_changed(v, old_mode);
    v->flag4 &= (uint8_t)~BANDWIDTH_25K; // the digital modes are 12.5 kHz
    if ((f->mode == IDENT_DMR) && (f->timeslot != 0)) {
        tx_target_vfo_set_timeslot(vfo, f->timeslot);
    }
    vfo_screen_mark_changed(vfo);
    dual_watch_paths_changed();
}

static bool handle(const ui_event_t *ev)
{
    if (ev->type == UI_EVENT_TIMER) {
        ident_result_t r;

        ident_radio_result(&r);
        bool changed = (r.seq != id.found.seq) || (r.mode != id.found.mode);
        uint32_t waited = systime_get_ms() - id.started;

        id.found = r;
        ui_timer_start(POLL_MS);
        // redrawn on a result, and once when nothing was found in time
        return changed || ((r.mode == IDENT_NONE) && (waited >= NOTHING_MS) && (waited < (NOTHING_MS + POLL_MS)));
    }
    if ((ev->type == UI_EVENT_KEY_PRESS) && (ev->key == UI_KEY_GREEN)) {
        if (id.found.mode == IDENT_NONE) {
            ui_key_beep(SOUND_ERROR);
            return false;
        }
        ident_screen_apply(id.vfo, &id.found);
        ui_pop();
        return false;
    }
    list_handle_back(ev);
    return false;
}

static void row(int index, const char *name, const char *value)
{
    list_view_row_t data = {.icon = ICONS_COUNT, .name = name, .value = value};

    list_view_draw_row(index, &data);
}

static void draw(void)
{
    char value[24];
    const ident_result_t *f = &id.found;
    const char *mode = ident_screen_mode_name(f->mode);
    uint32_t rx = id.channel.rx_freq;

    bars_draw_title(text(TEXT_IDENTIFY), NULL);
    snprintf(value, sizeof(value), "%lu.%05lu", (unsigned long)(rx / 100000), (unsigned long)(rx % 100000));
    row(0, text(TEXT_UI_RX), value);
    if (mode == NULL) {
        bool nothing = (systime_get_ms() - id.started) >= NOTHING_MS;

        row(1, text(TEXT_MODE), text(nothing ? TEXT_NO_DIGITAL_SIGNAL : TEXT_IDENTIFYING));
        bars_draw_keys(NULL, text(TEXT_UI_BACK));
        return;
    }
    row(1, text(TEXT_MODE), mode);
    ident_screen_draw_values(2, f);
    bars_draw_keys(text(TEXT_APPLY), text(TEXT_UI_BACK));
}

// The rows of what the mode found carries from row index on (its colour code, NAC ...; encrypted); the next row
int ident_screen_draw_values(int index, const ident_result_t *f)
{
    char value[24];
    int next = index;

    switch (f->mode) {
        case IDENT_DMR:
            snprintf(value, sizeof(value), "%d", f->value);
            row(next++, text(TEXT_COLOUR_CODE), value);
            if (f->timeslot != 0) {
                snprintf(value, sizeof(value), "%u", f->timeslot);
                row(next++, text(TEXT_TIMESLOT), value);
            }
            break;
        case IDENT_P25:
            snprintf(value, sizeof(value), "%03X", f->value);
            row(next++, "NAC", value);
            break;
        case IDENT_NXDN48:
        case IDENT_NXDN96:
            snprintf(value, sizeof(value), "%d", f->value);
            row(next++, "RAN", value);
            break;
        case IDENT_YSF:
            snprintf(value, sizeof(value), "%d", f->value);
            row(next++, "DG-ID", value);
            break;
        case IDENT_M17:
            if (f->value >= 0) {
                snprintf(value, sizeof(value), "%d", f->value);
                row(next++, "CAN", value);
            }
            break;
        default:
            break;
    }
    if (f->encrypted) {
        row(next++, text(TEXT_ENCRYPTED), text(TEXT_YES));
    }
    return next;
}

const ui_screen_t ident_screen = {
    .enter = enter,
    .leave = leave,
    .handle = handle,
    .draw = draw,
    .channel = channel,
};
