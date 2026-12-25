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
 * OpenDMR, menu: the radio options (menuRadioOptions.c, the DM-32 / MD-UV380 items in its order). All of them
 * are for the radio (band limits, DMR filter, scan, squelch, PTT, power...): stored now, used once it receives and
 * transmits.
 */

#include <stdio.h>
#include "util.h"
#include "settings.h"
#include "text.h"
#include "options.h"
#include "widgets.h"
#include "message_box.h"
#include "codeplug.h"
#include "vfo_screen.h"
#include "channel_screen.h"
#include "sms_screen.h"
#include "extra_options.h"
#include "ssb_tx.h"
#include "scan_zones.h"
#include "codeplug_text.h"

#define BAND_LIMITS_MODES     3 // off, on (the legacy bands), from the CPS
#define CAPTURE_TIMEOUT_MIN   2 // s
#define CAPTURE_TIMEOUT_MAX   90
#define SCAN_DELAY_MIN        1 // s
#define SCAN_DELAY_MAX        30
#define SCAN_STEP_MAX         15 // dwell: (1 + step) timeslots of 30 ms
#define TIMESLOT_MS           30
#define SCAN_MODES            3 // hold, pause, stop
#define SQUELCH_MIN           1 // 1 .. 21: 0 % .. 100 % in 5 % steps
#define SQUELCH_MAX           21
#define SQUELCH_PERCENT_STEP  5
#define SQUELCH_VHF           0 // settings.squelch_defaults[]
#define SQUELCH_220           1
#define SQUELCH_UHF           2
#define PRIVATE_CALL_MODES    3    // off, on, PTT (the main firmware's "auto" isn't offered)
#define USER_POWER_MAX        4100 // the PA DAC limits it to 4096 anyway (trxUpdate_PA_DAC_Drive())
#define USER_POWER_STEP       100
#define USER_POWER_SMALL_STEP 10 // SK2 held

/* Band limits: off, on, CPS */

static void band_limits_format(char *buffer, size_t size)
{
    switch (settings.tx_freq_limited) {
        case 0:
            snprintf(buffer, size, "%s", text(TEXT_OFF));
            break;
        case 1:
            snprintf(buffer, size, "%s", text(TEXT_ON));
            break;
        default:
            snprintf(buffer, size, "CPS");
            break;
    }
}

static void band_limits_change(int direction, uint8_t modifiers)
{
    (void)modifiers;
    settings.tx_freq_limited = (uint8_t)CLAMP(settings.tx_freq_limited + direction, 0, BAND_LIMITS_MODES - 1);
}

static const ui_custom_t band_limits = {
    .format = band_limits_format,
    .change = band_limits_change,
};

static const ui_number_t capture_timeout = {
    .value = &settings.dmr_capture_timeout,
    .min = CAPTURE_TIMEOUT_MIN,
    .max = CAPTURE_TIMEOUT_MAX,
    .step = 1,
    .unit = "s",
};

const ui_number_t options_scan_delay = {
    .value = &settings.scan_delay,
    .min = SCAN_DELAY_MIN,
    .max = SCAN_DELAY_MAX,
    .step = 1,
    .unit = "s",
};

/* Scan dwell: in timeslots, shown in ms */

static void scan_dwell_format(char *buffer, size_t size)
{
    snprintf(buffer, size, "%dms", TIMESLOT_MS + (settings.scan_step_time * TIMESLOT_MS));
}

static void scan_dwell_change(int direction, uint8_t modifiers)
{
    (void)modifiers;
    settings.scan_step_time = (uint8_t)CLAMP(settings.scan_step_time + direction, 0, SCAN_STEP_MAX);
}

static const ui_custom_t scan_dwell = {
    .format = scan_dwell_format,
    .change = scan_dwell_change,
};

static const text_id_t scan_modes[SCAN_MODES] = {TEXT_HOLD, TEXT_PAUSE, TEXT_STOP};

const ui_choice_t options_scan_mode = {
    .value = &settings.scan_mode_pause,
    .options = scan_modes,
    .count = SCAN_MODES,
};

static const ui_bit_t scan_on_boot = {
    .word = &settings.bitfield_options,
    .mask = SETTINGS_BIT_SCAN_ON_BOOT,
};

static const ui_bit_t boot_screen = {
    .word = &settings.bitfield_options,
    .mask = SETTINGS_BIT_BOOT_SCREEN,
};

/* Default squelch of the three bands, in percent */

static void squelch_format(int band, char *buffer, size_t size)
{
    snprintf(buffer, size, "%d%%", (settings.squelch_defaults[band] - 1) * SQUELCH_PERCENT_STEP);
}

static void squelch_change(int band, int direction)
{
    settings.squelch_defaults[band] =
        (uint8_t)CLAMP(settings.squelch_defaults[band] + direction, SQUELCH_MIN, SQUELCH_MAX);
}

static void squelch_vhf_format(char *buffer, size_t size)
{
    squelch_format(SQUELCH_VHF, buffer, size);
}

static void squelch_vhf_change(int direction, uint8_t modifiers)
{
    (void)modifiers;
    squelch_change(SQUELCH_VHF, direction);
}

static void squelch_220_format(char *buffer, size_t size)
{
    squelch_format(SQUELCH_220, buffer, size);
}

static void squelch_220_change(int direction, uint8_t modifiers)
{
    (void)modifiers;
    squelch_change(SQUELCH_220, direction);
}

static void squelch_uhf_format(char *buffer, size_t size)
{
    squelch_format(SQUELCH_UHF, buffer, size);
}

static void squelch_uhf_change(int direction, uint8_t modifiers)
{
    (void)modifiers;
    squelch_change(SQUELCH_UHF, direction);
}

static const ui_custom_t squelch_vhf = {
    .format = squelch_vhf_format,
    .change = squelch_vhf_change,
};

static const ui_custom_t squelch_220 = {
    .format = squelch_220_format,
    .change = squelch_220_change,
};

static const ui_custom_t squelch_uhf = {
    .format = squelch_uhf_format,
    .change = squelch_uhf_change,
};

static const ui_bit_t ptt_toggle = {
    .word = &settings.bitfield_options,
    .mask = SETTINGS_BIT_PTT_LATCH,
};

static const text_id_t private_call_modes[PRIVATE_CALL_MODES] = {TEXT_OFF, TEXT_ON, TEXT_PTT};

static const ui_choice_t private_calls = {
    .value = &settings.private_calls,
    .options = private_call_modes,
    .count = PRIVATE_CALL_MODES,
};

/* User power: the PA DAC value of the "user" power level, 16 bits; steps of 100, of 10 with SK2 held */

static void user_power_format(char *buffer, size_t size)
{
    snprintf(buffer, size, "%u", (unsigned)settings.user_power);
}

// The PA drive of the user power level, taken at each transmission (radio.c pa_drive())
static void user_power_change(int direction, uint8_t modifiers)
{
    int step = (modifiers & UI_MODIFIER_SK2) ? USER_POWER_SMALL_STEP : USER_POWER_STEP;

    settings.user_power = (uint16_t)CLAMP(settings.user_power + (direction * step), 0, USER_POWER_MAX);
}

static const ui_custom_t user_power = {
    .format = user_power_format,
    .change = user_power_change,
};

#define POWER_USER_LEVEL 9 // "+W-" (radio.c POWER_USER)

/* Default power: what a new channel or VFO starts with (then each keeps its own), and the channels set to 0 */

static void default_power_format(char *buffer, size_t size)
{
    snprintf(buffer, size, "%s", bars_power_label(settings.tx_power_level));
}

static void default_power_change(int direction, uint8_t modifiers)
{
    (void)modifiers;
    settings.tx_power_level = (uint8_t)CLAMP(settings.tx_power_level + direction, 0, POWER_USER_LEVEL);
}

static const ui_custom_t default_power = {
    .format = default_power_format,
    .change = default_power_change,
};

/* Power to all: the default power into every channel and both VFOs, asked first */

static message_box_t power_question;
static message_box_t power_result;
static char power_line[24];

static void power_to_all_answered(bool yes)
{
    int count;

    if (!yes) {
        return;
    }
    count = codeplug_set_all_power((uint8_t)(settings.tx_power_level + 1));
    vfo_screen_set_power((uint8_t)(settings.tx_power_level + 1));
    channel_screen_forget_power(); // the channel screen's power set with the keys gives way to it
    snprintf(power_line, sizeof(power_line), "%s %d", text(TEXT_POWER_TO_ALL_DONE), (count < 0) ? 0 : count);
    power_result = (message_box_t){.title = text(TEXT_POWER_TO_ALL),
                                   .line1 = (count < 0) ? text(TEXT_ERROR) : power_line,
                                   .close_ms = 2000};
    ui_push(&message_box_screen, &power_result);
}

static void power_to_all_format(char *buffer, size_t size)
{
    snprintf(buffer, size, "%s", bars_power_label(settings.tx_power_level));
}

static void power_to_all_select(void)
{
    power_question = (message_box_t){.title = text(TEXT_POWER_TO_ALL),
                                     .line1 = text(TEXT_POWER_TO_ALL_ASK),
                                     .line2 = bars_power_label(settings.tx_power_level),
                                     .buttons = MESSAGE_BOX_YES_NO,
                                     .answered = power_to_all_answered};
    ui_push(&message_box_screen, &power_question);
}

static const ui_custom_t power_to_all = {
    .format = power_to_all_format,
    .select = power_to_all_select,
};

static const ui_bit_t dmr_crc = {
    .word = &settings.bitfield_options,
    .mask = SETTINGS_BIT_DMR_CRC_IGNORED,
    .inverted = true,
};

/* SSB TX: USB / LSB channels transmit (ssb_tx.h); in RAM only, off again at the next start */

static void ssb_tx_format(char *buffer, size_t size)
{
    snprintf(buffer, size, "%s", text(ssb_tx_enabled ? TEXT_ON : TEXT_OFF));
}

static void ssb_tx_change(int direction, uint8_t modifiers)
{
    (void)modifiers;
    ssb_tx_enabled = (direction > 0) ? 1 : 0;
}

static const ui_custom_t ssb_tx_item = {
    .format = ssb_tx_format,
    .change = ssb_tx_change,
    .is_bool = true,
};

/* P25 trunking's voice channel hang (#498): after a followed call, on its voice channel this long (extra_options.h) */

static void p25_hang_format(char *buffer, size_t size)
{
    uint32_t ms = extra_options_p25_hang_ms();

    if ((ms % 1000) != 0) {
        snprintf(buffer, size, "%lu.%lu s", (unsigned long)(ms / 1000), (unsigned long)((ms % 1000) / 100));
    } else {
        snprintf(buffer, size, "%lu s", (unsigned long)(ms / 1000));
    }
}

static void p25_hang_change(int direction, uint8_t modifiers)
{
    (void)modifiers;
    extra_options_set_p25_hang((uint8_t)CLAMP(extra_options_p25_hang() + direction, 0, EXTRA_OPTIONS_P25_HANGS - 1));
}

static const ui_custom_t p25_hang = {
    .format = p25_hang_format,
    .change = p25_hang_change,
};

// Scan zones (#586): the zones the "all channels" scan covers, each switched on or off in a list (scan_zones.c);
// "All" when none is chosen
static int scan_zone_count(void)
{
    return codeplug_zone_count() - 1; // not "all channels" (the last one)
}

static codeplug_zone_t scan_zone; // 176 bytes: not on the UI task's stack
static codeplug_channel_t priority_channel;

static void scan_zone_name(int index, char *buffer, size_t size)
{
    if (codeplug_get_zone(index, &scan_zone)) {
        codeplug_text_name(scan_zone.name, CODEPLUG_NAME_LENGTH, buffer, size);
    } else {
        snprintf(buffer, size, "--");
    }
}

static void scan_zone_value(int index, char *buffer, size_t size)
{
    bool on = codeplug_get_zone(index, &scan_zone) && scan_zones_has(scan_zone.index);

    snprintf(buffer, size, "%s", text(on ? TEXT_ON : TEXT_OFF));
}

static void scan_zone_pick(int index)
{
    if (codeplug_get_zone(index, &scan_zone)) {
        scan_zones_set(scan_zone.index, !scan_zones_has(scan_zone.index));
        ui_redraw();
    }
}

static const ui_pick_list_t scan_zones_list = {
    .title = TEXT_SCAN_ZONES,
    .icon = ICONS_ZONE,
    .count = scan_zone_count,
    .name = scan_zone_name,
    .value = scan_zone_value,
    .pick = scan_zone_pick,
};

static void scan_zones_format(char *buffer, size_t size)
{
    int n = scan_zones_count();

    if (n == 0) {
        snprintf(buffer, size, "%s", text(TEXT_ALL));
    } else {
        snprintf(buffer, size, "%d", n);
    }
}

static void scan_zones_select(void)
{
    ui_push(&pick_list_screen, (void *)&scan_zones_list);
}

static const ui_custom_t scan_zones_item = {
    .format = scan_zones_format,
    .select = scan_zones_select,
};

// Priority channel (#548, scan_zones.c): Off or a channel in use, LEFT / RIGHT and the knob step through them
static void scan_priority_format(char *buffer, size_t size)
{
    int number = scan_priority_channel();
    char name[48];

    if ((number == 0) || !codeplug_get_channel(number, &priority_channel)) {
        snprintf(buffer, size, "%s", text(TEXT_OFF));
        return;
    }
    codeplug_text_name(priority_channel.name, CODEPLUG_NAME_LENGTH, name, sizeof(name));
    snprintf(buffer, size, "%d %s", number, name);
}

static void scan_priority_change(int direction, uint8_t modifiers)
{
    int number = scan_priority_channel();

    (void)modifiers;
    if (number == 0) {
        number = (direction > 0) ? CODEPLUG_CHANNELS_MIN - 1 : CODEPLUG_CHANNELS_MAX + 1;
    }
    for (number += direction; (number >= CODEPLUG_CHANNELS_MIN) && (number <= CODEPLUG_CHANNELS_MAX); number += direction) {
        if (codeplug_channel_in_use(number)) {
            break;
        }
    }
    scan_priority_set(number); // past the first or the last: Off
}

static const ui_custom_t scan_priority = {
    .format = scan_priority_format,
    .change = scan_priority_change,
};

static const ui_item_t radio_options_items[] = {
    {TEXT_BAND_LIMITS, ICONS_COUNT, UI_ITEM_CUSTOM, &band_limits, NULL},
    {TEXT_DMR_FILTER_TIMEOUT, ICONS_COUNT, UI_ITEM_NUMBER, &capture_timeout, NULL},
    {TEXT_SCAN_DELAY, ICONS_COUNT, UI_ITEM_NUMBER, &options_scan_delay, NULL},
    {TEXT_SCAN_DWELL_TIME, ICONS_COUNT, UI_ITEM_CUSTOM, &scan_dwell, NULL},
    {TEXT_SCAN_MODE, ICONS_COUNT, UI_ITEM_CHOICE, &options_scan_mode, NULL},
    {TEXT_SCAN_ON_BOOT, ICONS_COUNT, UI_ITEM_BIT, &scan_on_boot, NULL},
    {TEXT_SCAN_ZONES, ICONS_COUNT, UI_ITEM_CUSTOM, &scan_zones_item, NULL},
    {TEXT_SCAN_PRIORITY, ICONS_COUNT, UI_ITEM_CUSTOM, &scan_priority, NULL},
    {TEXT_BOOT_SCREEN, ICONS_COUNT, UI_ITEM_BIT, &boot_screen, NULL},
    {TEXT_SQUELCH_VHF, ICONS_COUNT, UI_ITEM_CUSTOM, &squelch_vhf, NULL},
    {TEXT_SQUELCH_220, ICONS_COUNT, UI_ITEM_CUSTOM, &squelch_220, NULL},
    {TEXT_SQUELCH_UHF, ICONS_COUNT, UI_ITEM_CUSTOM, &squelch_uhf, NULL},
    {TEXT_PTT_TOGGLE, ICONS_COUNT, UI_ITEM_BIT, &ptt_toggle, NULL},
    {TEXT_PRIVATE_CALL_HANDLING, ICONS_COUNT, UI_ITEM_CHOICE, &private_calls, NULL},
    {TEXT_DEFAULT_POWER, ICONS_COUNT, UI_ITEM_CUSTOM, &default_power, NULL},
    {TEXT_POWER_TO_ALL, ICONS_COUNT, UI_ITEM_CUSTOM, &power_to_all, NULL},
    {TEXT_USER_POWER, ICONS_COUNT, UI_ITEM_CUSTOM, &user_power, NULL},
    {TEXT_DMR_CRC, ICONS_COUNT, UI_ITEM_BIT, &dmr_crc, NULL},
    {TEXT_SMS_FORMAT, ICONS_COUNT, UI_ITEM_CUSTOM, &sms_format_item, NULL},
    {TEXT_P25_HANG, ICONS_COUNT, UI_ITEM_CUSTOM, &p25_hang, NULL},
    {TEXT_SSB_TX, ICONS_COUNT, UI_ITEM_CUSTOM, &ssb_tx_item, NULL},
};

const ui_list_t radio_options = {
    .title = TEXT_RADIO_OPTIONS,
    .items = radio_options_items,
    .count = sizeof(radio_options_items) / sizeof(radio_options_items[0]),
};
