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
 * OpenDMR, menu: the general options (menuGeneralOptions.c, the DM-32 / MD-UV380 items in its order). Key long
 * and key repeat are used at once by the input service, the battery calibration by the battery service; the
 * others are stored for the services that will use them (auto lock, eco level, auto power off, GPS...).
 */

#include "number_entry.h"
#include <stdio.h>
#include "util.h"
#include "settings.h"
#include "extra_options.h"
#include "codeplug.h"
#include "text.h"
#include "options.h"
#include "list_screen.h"
#include "gps.h"
#include "security.h"
#include "pin_screen.h"
#include "nxdn_id.h"

#define KEY_TIMER_MIN      1  // 100 ms units; never 0 (the main firmware: else the watchdog may kick in)
#define KEY_TIMER_MAX      90 // 9 s
#define AUTOLOCK_MAX       30 // 30 s units: 15 min
#define BATTERY_CAL_MASK   0x0F
#define BATTERY_CAL_ZERO   5 // lower 4 bits: 0.1 V units from -0.5 V (0) to +0.5 V (10)
#define BATTERY_CAL_MAX    10
#define ECO_LEVEL_MAX      5
#define SLEEP_UNIT_MIN     30
#define SLEEP_SKIPPED      5 // 150 min isn't offered: 0, 30, 60, 90, 120, 180 min
#define SLEEP_MAX          6
#define HOTSPOT_TYPES      3 // off, MMDVM, BlueDV
#define GPS_MODES          4 // settings.gps: gps.h GPS_MODE_x

/* Key long, key repeat: 100 ms units, shown as seconds */

static void tenths_format(uint8_t value, char *buffer, size_t size)
{
    snprintf(buffer, size, "%u.%us", (unsigned)(value / 10), (unsigned)(value % 10));
}

static void tenths_change(uint8_t *value, int direction)
{
    *value = (uint8_t)CLAMP(*value + direction, KEY_TIMER_MIN, KEY_TIMER_MAX);
}

static void key_long_format(char *buffer, size_t size)
{
    tenths_format(settings.keypad_timer_long, buffer, size);
}

static void key_long_change(int direction, uint8_t modifiers)
{
    (void)modifiers;
    tenths_change(&settings.keypad_timer_long, direction);
}

static const ui_custom_t key_long = {
    .format = key_long_format,
    .change = key_long_change,
};

static void key_repeat_format(char *buffer, size_t size)
{
    tenths_format(settings.keypad_timer_repeat, buffer, size);
}

static void key_repeat_change(int direction, uint8_t modifiers)
{
    (void)modifiers;
    tenths_change(&settings.keypad_timer_repeat, direction);
}

static const ui_custom_t key_repeat = {
    .format = key_repeat_format,
    .change = key_repeat_change,
};

/* Auto lock: 30 s units, shown in minutes */

static void autolock_format(char *buffer, size_t size)
{
    unsigned value = settings.autolock_timer;

    if (value == 0) {
        snprintf(buffer, size, "%s", text(TEXT_OFF));
    } else if (value & 1) {
        snprintf(buffer, size, "%u.5min", value / 2);
    } else {
        snprintf(buffer, size, "%umin", value / 2);
    }
}

static void autolock_change(int direction, uint8_t modifiers)
{
    (void)modifiers;
    settings.autolock_timer = (uint8_t)CLAMP(settings.autolock_timer + direction, 0, AUTOLOCK_MAX);
}

static const ui_custom_t autolock = {
    .format = autolock_format,
    .change = autolock_change,
};

// The auto lock takes the PTT too (on, as the main firmware) or the keypad only (#442; extra_options.h)
static void autolock_ptt_format(char *buffer, size_t size)
{
    snprintf(buffer, size, "%s", text(extra_option(EXTRA_OPTION_AUTOLOCK_PTT_FREE) ? TEXT_OFF : TEXT_ON));
}

static void autolock_ptt_change(int direction, uint8_t modifiers)
{
    (void)modifiers;
    extra_option_set(EXTRA_OPTION_AUTOLOCK_PTT_FREE, direction < 0);
}

static const ui_custom_t autolock_ptt = {
    .format = autolock_ptt_format,
    .change = autolock_ptt_change,
    .is_bool = true,
};

/* Hotspot: off, MMDVM, BlueDV (only through the cable, later) */

static void hotspot_format(char *buffer, size_t size)
{
    static const char *const types[HOTSPOT_TYPES] = {NULL, "MMDVM", "BlueDV"};
    uint8_t type = settings.hotspot_type;

    snprintf(buffer, size, "%s", ((type == 0) || (type >= HOTSPOT_TYPES)) ? text(TEXT_OFF) : types[type]);
}

static void hotspot_change(int direction, uint8_t modifiers)
{
    (void)modifiers;
    settings.hotspot_type = (uint8_t)CLAMP(settings.hotspot_type + direction, 0, HOTSPOT_TYPES - 1);
}

static const ui_custom_t hotspot = {
    .format = hotspot_format,
    .change = hotspot_change,
};

/* Battery calibration: -0.5 V .. +0.5 V, the upper 4 bits kept */

static void battery_cal_format(char *buffer, size_t size)
{
    int cal = (settings.battery_calibration & BATTERY_CAL_MASK) - BATTERY_CAL_ZERO;

    snprintf(buffer, size, "%c0.%dV", ((cal == 0) ? ' ' : ((cal > 0) ? '+' : '-')), ((cal < 0) ? -cal : cal));
}

static void battery_cal_change(int direction, uint8_t modifiers)
{
    int value = CLAMP((settings.battery_calibration & BATTERY_CAL_MASK) + direction, 0, BATTERY_CAL_MAX);

    (void)modifiers;
    settings.battery_calibration = (uint8_t)((settings.battery_calibration & ~BATTERY_CAL_MASK) | value);
}

static const ui_custom_t battery_cal = {
    .format = battery_cal_format,
    .change = battery_cal_change,
};

static const ui_number_t eco_level = {
    .value = &settings.eco_level,
    .min = 0,
    .max = ECO_LEVEL_MAX,
    .step = 1,
};

static const ui_bit_t safe_power_on = {
    .word = &settings.bitfield_options,
    .mask = SETTINGS_BIT_SAFE_POWER_ON,
};

/* Auto sleep: 30 min units, 150 min skipped */

static void sleep_format(char *buffer, size_t size)
{
    if (settings.auto_sleep == 0) {
        snprintf(buffer, size, "%s", text(TEXT_NO));
    } else {
        snprintf(buffer, size, "%u", (unsigned)(settings.auto_sleep * SLEEP_UNIT_MIN));
    }
}

static void sleep_change(int direction, uint8_t modifiers)
{
    int value = settings.auto_sleep + direction;

    (void)modifiers;
    if (value == SLEEP_SKIPPED) {
        value += direction;
    }
    settings.auto_sleep = (uint8_t)CLAMP(value, 0, SLEEP_MAX);
}

static const ui_custom_t auto_sleep = {
    .format = sleep_format,
    .change = sleep_change,
};

/* Auto sleep with RF (a signal heard counts as a key): only when the auto sleep is on */

static void sleep_with_rf_format(char *buffer, size_t size)
{
    if (settings.auto_sleep == 0) {
        snprintf(buffer, size, "%s", text(TEXT_N_A));
    } else {
        snprintf(buffer, size, "%s", text((settings.bitfield_options & SETTINGS_BIT_SLEEP_WITH_RF) ? TEXT_ON : TEXT_OFF));
    }
}

static void sleep_with_rf_change(int direction, uint8_t modifiers)
{
    (void)modifiers;
    if (settings.auto_sleep != 0) {
        settings.bitfield_options = (direction > 0) ? (settings.bitfield_options | SETTINGS_BIT_SLEEP_WITH_RF)
                                                    : (settings.bitfield_options & ~SETTINGS_BIT_SLEEP_WITH_RF);
    }
}

static const ui_custom_t sleep_with_rf = {
    .format = sleep_with_rf_format,
    .change = sleep_with_rf_change,
    .is_bool = true,
};

/* Satellite: manual / auto */

static void satellite_format(char *buffer, size_t size)
{
    snprintf(buffer, size, "%s",
             text((settings.bitfield_options & SETTINGS_BIT_SATELLITE_AUTO) ? TEXT_AUTO : TEXT_MANUAL));
}

static void satellite_change(int direction, uint8_t modifiers)
{
    (void)modifiers;
    settings.bitfield_options = (direction > 0) ? (settings.bitfield_options | SETTINGS_BIT_SATELLITE_AUTO)
                                                : (settings.bitfield_options & ~SETTINGS_BIT_SATELLITE_AUTO);
}

static const ui_custom_t satellite = {
    .format = satellite_format,
    .change = satellite_change,
};

static void sat_elevation_format(char *buffer, size_t size)
{
    snprintf(buffer, size, "%u°", (unsigned)extra_options_sat_elevation());
}

static void sat_elevation_change(int direction, uint8_t modifiers)
{
    (void)modifiers;
    extra_options_set_sat_elevation(
        (uint8_t)CLAMP(extra_options_sat_elevation() + direction, 0, EXTRA_OPTIONS_SAT_ELEVATION_MAX));
}

static const ui_custom_t sat_elevation = {
    .format = sat_elevation_format,
    .change = sat_elevation_change,
};

/* GPS: none (not detected, can't be changed), off, on, NMEA (sentences out of the cable) */

static void gps_format(char *buffer, size_t size)
{
    switch (settings.gps) {
        case GPS_MODE_OFF:
            snprintf(buffer, size, "%s", text(TEXT_OFF));
            break;
        case GPS_MODE_ON:
            snprintf(buffer, size, "%s", text(TEXT_ON));
            break;
        case GPS_MODE_ON_NMEA:
            snprintf(buffer, size, "NMEA");
            break;
        default:
            snprintf(buffer, size, "%s", text(TEXT_NONE));
            break;
    }
}

// The DM-32 always has the module: "not detected" (the default settings) counts as off
static void gps_change(int direction, uint8_t modifiers)
{
    (void)modifiers;
    if (settings.gps >= GPS_MODES) {
        return;
    }
    settings.gps = (uint8_t)CLAMP(MAX(settings.gps, GPS_MODE_OFF) + direction, GPS_MODE_OFF, GPS_MODES - 1);
    gps_set_enabled(settings.gps >= GPS_MODE_ON);
}

static const ui_custom_t gps = {
    .format = gps_format,
    .change = gps_change,
};

/* User DMR ID: the one of the codeplug; the left key opens the number entry */

static void own_id_format(char *buffer, size_t size)
{
    snprintf(buffer, size, "%lu", (unsigned long)codeplug_get_dmr_id());
}

// menuNumericalEntryOpenOwnId()
static void own_id_select(void)
{
    ui_push(&number_entry_screen, NUMBER_ENTRY_OWN_ID);
}

static const ui_custom_t own_id = {
    .format = own_id_format,
    .select = own_id_select,
};

/* NXDN ID (nxdn_id.h): its own, or the DMR ID's (shown as "= DMR ID" then); the left key opens the number entry */

static void nxdn_id_format(char *buffer, size_t size)
{
    if (nxdn_id_stored() == 0) {
        snprintf(buffer, size, "%u (DMR ID)", (unsigned)nxdn_id_get());
    } else {
        snprintf(buffer, size, "%u", (unsigned)nxdn_id_stored());
    }
}

static void nxdn_id_select(void)
{
    ui_push(&number_entry_screen, NUMBER_ENTRY_NXDN_ID);
}

static const ui_custom_t nxdn_id_item = {
    .format = nxdn_id_format,
    .select = nxdn_id_select,
};

/* The menus open where they were left also after a restart (ui/list.c; while on, always) */

static void menu_places_format(char *buffer, size_t size)
{
    snprintf(buffer, size, "%s", text(ui_list_places_kept() ? TEXT_ON : TEXT_OFF));
}

static void menu_places_change(int direction, uint8_t modifiers)
{
    (void)modifiers;
    ui_list_places_keep(direction > 0);
}

static const ui_custom_t menu_places = {
    .format = menu_places_format,
    .change = menu_places_change,
    .is_bool = true,
};

/* The power-on PIN, the lock PIN (security.h): turning one on without a PIN asks for one first */

static void on_off_format(bool on, char *buffer, size_t size)
{
    snprintf(buffer, size, "%s", text(on ? TEXT_ON : TEXT_OFF));
}

static void pin_switch(bool on, void (*set)(bool on), void *set_screen)
{
    if (on && !security_has_pin()) {
        ui_push(&pin_screen, set_screen);
    } else {
        set(on);
    }
}

static void boot_pin_format(char *buffer, size_t size)
{
    on_off_format(security_boot_pin_on(), buffer, size);
}

static void boot_pin_change(int direction, uint8_t modifiers)
{
    (void)modifiers;
    pin_switch(direction > 0, security_set_boot_pin, PIN_SCREEN_SET_BOOT);
}

static const ui_custom_t boot_pin = {
    .format = boot_pin_format,
    .change = boot_pin_change,
    .is_bool = true,
};

static void lock_pin_format(char *buffer, size_t size)
{
    on_off_format(security_lock_pin_on(), buffer, size);
}

static void lock_pin_change(int direction, uint8_t modifiers)
{
    (void)modifiers;
    pin_switch(direction > 0, security_set_lock_pin, PIN_SCREEN_SET_LOCK);
}

static const ui_custom_t lock_pin = {
    .format = lock_pin_format,
    .change = lock_pin_change,
    .is_bool = true,
};

static void change_pin_format(char *buffer, size_t size)
{
    snprintf(buffer, size, "%s", security_has_pin() ? "****" : text(TEXT_NONE));
}

static void change_pin_select(void)
{
    ui_push(&pin_screen, PIN_SCREEN_SET);
}

static const ui_custom_t change_pin = {
    .format = change_pin_format,
    .select = change_pin_select,
};

static const ui_item_t general_options_items[] = {
    {TEXT_KEY_LONG, ICONS_COUNT, UI_ITEM_CUSTOM, &key_long, NULL},
    {TEXT_KEY_REPEAT, ICONS_COUNT, UI_ITEM_CUSTOM, &key_repeat, NULL},
    {TEXT_AUTO_LOCK, ICONS_COUNT, UI_ITEM_CUSTOM, &autolock, NULL},
    {TEXT_AUTO_LOCK_PTT, ICONS_COUNT, UI_ITEM_CUSTOM, &autolock_ptt, NULL},
    {TEXT_LOCK_PIN, ICONS_COUNT, UI_ITEM_CUSTOM, &lock_pin, NULL},
    {TEXT_BOOT_PIN, ICONS_COUNT, UI_ITEM_CUSTOM, &boot_pin, NULL},
    {TEXT_CHANGE_PIN, ICONS_COUNT, UI_ITEM_CUSTOM, &change_pin, NULL},
    {TEXT_HOTSPOT_MODE, ICONS_COUNT, UI_ITEM_CUSTOM, &hotspot, NULL},
    {TEXT_BATTERY_CALIBRATION, ICONS_COUNT, UI_ITEM_CUSTOM, &battery_cal, NULL},
    {TEXT_ECO_LEVEL, ICONS_COUNT, UI_ITEM_NUMBER, &eco_level, NULL},
    {TEXT_SAFE_POWER_ON, ICONS_COUNT, UI_ITEM_BIT, &safe_power_on, NULL},
    {TEXT_AUTO_SLEEP, ICONS_COUNT, UI_ITEM_CUSTOM, &auto_sleep, NULL},
    {TEXT_SLEEP_WITH_RF, ICONS_COUNT, UI_ITEM_CUSTOM, &sleep_with_rf, NULL},
    {TEXT_SATELLITE_SHORT, ICONS_COUNT, UI_ITEM_CUSTOM, &satellite, NULL},
    {TEXT_SAT_FILTER_ELEVATION, ICONS_COUNT, UI_ITEM_CUSTOM, &sat_elevation, NULL},
    {TEXT_GPS, ICONS_COUNT, UI_ITEM_CUSTOM, &gps, NULL},
    {TEXT_MENU_PLACES, ICONS_COUNT, UI_ITEM_CUSTOM, &menu_places, NULL},
    {TEXT_USER_DMR_ID, ICONS_COUNT, UI_ITEM_CUSTOM, &own_id, NULL},
    {TEXT_NXDN_ID, ICONS_COUNT, UI_ITEM_CUSTOM, &nxdn_id_item, NULL},
};

const ui_list_t general_options = {
    .title = TEXT_GENERAL_OPTIONS,
    .items = general_options_items,
    .count = sizeof(general_options_items) / sizeof(general_options_items[0]),
};
