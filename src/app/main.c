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
 * OpenDMR (docs/architecture.md, docs/ui-design.md 6): start. The hardware, the services, the input and
 * cable link tasks, then the UI with the channel screen as the home screen.
 */

#include <stdio.h>
#include "debug_log.h"
#include "keymap.h"
#include "quick_keys.h"
#include "FreeRTOS.h"
#include "task.h"
#include "hw.h"
#include "hal.h"
#include "panel.h"
#include "theme.h"
#include "keys.h"
#include "rotary.h"
#include "leds.h"
#include "backlight.h"
#include "display.h"
#include "vfo_screen.h"
#include "fm_radio.h"
#include "radio.h"
#include "gps.h"
#include "rx_capture.h"
#include "sstv_rx.h"
#include "sstv_tx.h"
#include "sound.h"
#include "flash.h"
#include "systime.h"
#include "cable_link.h"
#include "settings.h"
#include "language.h"
#include "codeplug.h"
#include "dmr_ids.h"
#include "adc.h"
#include "battery.h"
#include "datetime.h"
#include "input.h"
#include "ui.h"
#include "trx.h"
#include "list_screen.h"
#include "channel_screen.h"
#include "hotspot.h"
#include "hotspot_screen.h"
#include "cps_screen.h"
#include "security.h"
#include "extra_options.h"
#include "scan_zones.h"
#include "freq_cal.h"
#include "pin_screen.h"
#include "lock_screen.h"
#include "boot_screen.h"
#include "scan.h"
#include "cli.h"
#include "sms.h"
#include "sms_screen.h"
#include "aprs_station.h"
#include "p25_lockouts.h"
#include "fwdata.h"
#include "sleep.h"

volatile unsigned long freertos_assert_line = 0;

// The screens that go over all others: the hotspot's (not while secured: security.h), the CPS's
static bool screen_hooks(const ui_event_t *ev)
{
    if (sleep_hook(ev)) { // the auto sleep, first: a key from the cable that wakes the radio does only that
        return true;
    }
    cli_ui_event(ev); // the command line's "set vfo=" and "dual on|off" (cli_ui.c)
    language_poll(); // languages or fonts written by the CPS
    if ((ev->type == UI_EVENT_DATA) && (ev->what & (UI_DATA_TIME | UI_DATA_GPS)) &&
        (ui_top_screen() != &boot_screen)) {
        display_theme_apply(); // the auto theme: light by day, dark at night
    }
    return (!security_secured() && hotspot_screen_hook(ev)) || cps_screen_hook(ev) || fm_radio_hook(ev);
}

int main(void)
{
    clock_init();
    pins_init();
    irq_init();
    leds_init();

    flash_init();
    fwdata_check(); // the overlays and the accented letters in the data flash: this build's?
    debug_log_init();
    security_load();
    extra_options_load();
    scan_zones_load();
    sms_init();
    panel_init();
    theme_init();
    backlight_set_percent(100);

    keys_init();
    rotary_init();

    settings_load();
    display_light_start();
    codeplug_init();
    p25_lockouts_load();
    dmr_ids_init();
    const ui_screen_t *lock = lock_screen_start();
    keymap_load();
    language_load();
    ui_list_places_load();
    quick_keys_init();
    radio_init(); // the factory calibration, the FD6818 and the baseband
    freq_cal_load(); // the frequency correction, before the first channel is tuned
    datetime_init();
    adc_init();
    battery_sample_1s(); // a first value before the screen shows it

    systick_init(configTICK_RATE_HZ);
    systime_init();
    debug_log_start(); // the version, the clock, the last reset into the debug log
    hotspot_init();
    cable_link_cli = cli_command; // the command line over the cable (docs/cli.md, tools/debug/radio.py)
    cable_link_init();
    input_start();
    radio_start();
    gps_start();
    rx_capture_start(); // debug: the received AMBE frames to the flash
    sstv_rx_init();     // the SSTV receiver's flash writer
    sstv_tx_init();     // the SSTV sender
    sound_start();
    sound_play_boot();
    display_theme_apply(); // the settings and the clock read
    ui_set_event_hook(screen_hooks);
    sms_screen_init();
    aprs_station_init();
    // the power-on PIN first, else the lock screen (the lock PIN), else the FM radio if it was on
    const ui_screen_t *on_top = security_boot_locked()
                                    ? &pin_screen
                                    : (lock ? lock : (fm_radio_was_playing() ? &fm_radio_screen : boot_screen_start()));

    if (on_top == &fm_radio_screen) {
        scan_on_boot_cancel(); // the FM radio kept on: no scan behind it, nor when a call takes it home
    }
    ui_start(
        ((settings_valid() && (settings.initial_menu_number == VFO_SCREEN_MENU_VFO)) ? &vfo_screen : &channel_screen),
        on_top);
    if (!trx_locked()) { // the RF chip's values didn't lock: say so, with what was read (no transmitting)
        char detail[UI_NOTICE_TEXT_MAX + 1];
        uint16_t rf_id, rf_3d;
        const char *name = trx_chip_name();

        trx_start_ids(&rf_id, &rf_3d);
        snprintf(detail, sizeof(detail), "PLL no lock: %s %04X/%04X, TX off", name ? name : "?", (unsigned)rf_id,
                 (unsigned)rf_3d);
        ui_notify_text(TEXT_RF_NO_LOCK, detail, UI_NOTICE_ERROR, UI_NOTICE_MS_MAX);
    }
    systime_watchdog_start(); // a stall from here on resets the radio

    vTaskStartScheduler();

    // not reached: the scheduler doesn't return
    leds_red(true);
    for (;;) {
    }
}
