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
 * OpenDMR, screen: a frequency typed on the keypad (freq_entry.h). Plain, as the other entries (pin_screen.c): the
 * digits large under the title bar, an accent underline, the frequency now under it.
 */

#include <stdio.h>
#include "widgets.h"
#include "draw.h"
#include "fonts.h"
#include "freq_entry.h"

#define DIGITS     8 // MHz with 5 decimals (10 Hz)
#define DOT_AFTER  3
#define FIELD_Y    (HEADER_LINE_Y + 6)
#define FIELD_H    68
#define UNDERLINE_H 2
#define HINT_Y     (FIELD_Y + FIELD_H + 8)

static const freq_entry_t *request;
static digit_entry_t entry;

static void enter(void *arg)
{
    if (arg != NULL) {
        request = (const freq_entry_t *)arg;
        entry = (digit_entry_t){.max = DIGITS, .dot_after = DOT_AFTER, .zero_fill = true};
    }
}

static bool take(uint32_t frequency)
{
    if (!request->set(frequency)) {
        return false;
    }
    ui_pop();
    return true;
}

static bool handle(const ui_event_t *ev)
{
    if (digit_entry_handle(&entry, ev, take)) {
        return true;
    }
    // nothing typed: the left key or the back key closes it (the value as it was)
    if (((ev->type == UI_EVENT_KEY_PRESS) && (ev->key == UI_KEY_GREEN)) ||
        ((ev->type == UI_EVENT_KEY_RELEASE) && (ev->key == UI_KEY_RED))) {
        ui_pop();
    }
    return false;
}

static void draw(void)
{
    char now[16];
    char line[40];

    bars_draw_title(text(request->title), NULL);
    draw_text(FB_WIDTH - WIDGET_SAFE, FIELD_Y + 3, "MHz", FREQ_UNIT_FONT, FONT_ALIGN_RIGHT, THEME_COLOUR_TEXT_DIM);
    (void)digit_entry_draw_freq(&entry, WIDGET_SAFE, FIELD_Y + 51 - FREQ_STYLE_VFO.large->ascent, &FREQ_STYLE_VFO);
    draw_fill_rect(WIDGET_SAFE, FIELD_Y + FIELD_H - UNDERLINE_H, FB_WIDTH - (2 * WIDGET_SAFE), UNDERLINE_H,
                   THEME_COLOUR_ACCENT);
    digit_entry_format_frequency(request->now(), now, sizeof(now));
    snprintf(line, sizeof(line), "%s: %s MHz", text(TEXT_UI_NOW), now);
    draw_text(WIDGET_SAFE, HINT_Y, line, &font_roboto17, FONT_ALIGN_LEFT, THEME_COLOUR_TEXT_LABEL);
    bars_draw_keys(text(TEXT_UI_OK), text((entry.count > 0) ? TEXT_UI_DELETE : TEXT_UI_BACK));
}

const ui_screen_t freq_entry_screen = {
    .enter = enter,
    .handle = handle,
    .draw = draw,
};
