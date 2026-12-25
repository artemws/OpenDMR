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
 * OpenDMR, app: the auto sleep applied by the UI task (sleep.h). The input task decides (idle.c: no key for the auto
 * sleep time; any key or the knob wakes) and tells with UI_DATA_SLEEP; this follows input_asleep() against what it
 * applied, the events being merged. Asleep: the backlight and the panel off, the receiver off (radio_sleep(): the
 * channel kept), the GPS module off, an FM broadcast paused. Awake: all as before, the screen drawn again; the radio
 * is where it was, no screen changed.
 */

#include "settings.h"
#include "panel.h"
#include "display.h"
#include "radio.h"
#include "fm_broadcast.h"
#include "gps.h"
#include "input.h"
#include "sleep.h"

static bool applied;
static bool broadcast_paused; // an FM broadcast was playing: back on at the wake

static void apply(bool on)
{
    if (on == applied) {
        return;
    }
    applied = on;
    if (on) {
        display_light_sleep(true);
        panel_sleep(true);
        radio_sleep(true);
        broadcast_paused = fm_broadcast_is_on();
        if (broadcast_paused) {
            fm_broadcast_pause(true);
        }
        gps_set_enabled(false);
        return;
    }
    panel_sleep(false);
    radio_sleep(false);
    if (broadcast_paused && fm_broadcast_is_on()) {
        fm_broadcast_pause(false);
    }
    broadcast_paused = false;
    gps_set_enabled(settings_valid() && (settings.gps >= GPS_MODE_ON));
    ui_redraw();
    display_light_sleep(false);
}

bool sleep_hook(const ui_event_t *ev)
{
    if (applied && ((ev->type == UI_EVENT_KEY_PRESS) || (ev->type == UI_EVENT_ROTARY))) {
        input_wake(); // a key from the cable (the keys' own wake the input task, which posts none)
        apply(false);
        return true;
    }
    if ((ev->type == UI_EVENT_DATA) && (ev->what & UI_DATA_SLEEP)) {
        apply(input_asleep());
    }
    return false;
}
