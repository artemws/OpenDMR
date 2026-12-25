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
 * OpenDMR, service: the auto sleep and the auto lock (idle.h). From applicationMain.c and batteryAndPowerManagement.c
 * apoTick() of the main firmware, whose auto power off became a sleep: with the knob on the power can't be cut.
 *
 * Auto sleep (settings.auto_sleep, 30 minute units, 0 off): no key nor knob for that long puts the radio to sleep
 * (input.c: screen, receiver, GPS and FM broadcast off; any key wakes it where it was). The time starts again while
 * transmitting or scanning, and while a signal is heard with "RF is activity" on. Auto lock (settings.autolock_timer,
 * 30 second units, 0 off): no key nor knob for that long locks the keypad and the PTT, on the home screens only (they
 * take UI_DATA_AUTOLOCK; another screen on top ignores it). The cable in use (the CPS, an update) counts as a key: no
 * lock and no sleep half way through a codeplug write.
 */

#include "settings.h"
#include "systime.h"
#include "radio.h"
#include "ui.h"
#include "cable_link.h"
#include "idle.h"

#define SLEEP_UNIT_MS    (30UL * 60UL * 1000UL)
#define AUTOLOCK_UNIT_MS 30000UL
#define CABLE_ACTIVE_MS  2000UL // a request this recent: the cable in use

static volatile uint32_t activity_ms; // the last key or knob
static uint32_t sleep_from_ms;        // the auto sleep counts from here
static volatile bool sleep_asked;     // idle_sleep_now()
static bool autolock_asked = false;

void idle_activity(void)
{
    activity_ms = systime_get_ms();
    autolock_asked = false;
}

void idle_sleep_now(void)
{
    sleep_asked = true;
}

bool idle_check_1s(void)
{
    uint32_t now = systime_get_ms();

    if (cable_link_used_within(CABLE_ACTIVE_MS) && !sleep_asked) {
        idle_activity();
    }
    if ((settings.autolock_timer != 0) && !autolock_asked &&
        ((now - activity_ms) >= (settings.autolock_timer * AUTOLOCK_UNIT_MS))) {
        ui_event_t ev = {.type = UI_EVENT_DATA, .what = UI_DATA_AUTOLOCK};

        autolock_asked = ui_post(&ev); // once, until the next key
    }

    if ((int32_t)(activity_ms - sleep_from_ms) > 0) {
        sleep_from_ms = activity_ms;
    }
    if (radio_is_transmitting() || radio_is_scanning() ||
        ((settings.bitfield_options & SETTINGS_BIT_SLEEP_WITH_RF) && radio_audio_heard())) {
        sleep_from_ms = now;
    }
    if (sleep_asked) {
        sleep_asked = false;
        return true;
    }
    if (settings.auto_sleep == 0) {
        sleep_from_ms = now;
        return false;
    }
    return (now - sleep_from_ms) >= (settings.auto_sleep * SLEEP_UNIT_MS);
}
