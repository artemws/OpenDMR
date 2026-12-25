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
 * OpenDMR: the menus as tables. Items and icons as the main firmware's menus (menuSystem.c mainMenuItems[],
 * menuSetEntryIconForMenu(), menuOptions.c, menuDisplayOptions.c); the screens not written yet open the "not yet" page.
 */

#include <stdio.h>
#include "util.h"
#include "settings.h"
#include "language.h"
#include "display.h"
#include "theme.h"
#include "extra_options.h"
#include "text.h"
#include "options.h"
#include "contacts.h"
#include "channel_details.h"
#include "rssi_screen.h"
#include "detect_screen.h"
#include "fm_radio.h"
#include "gps_screen.h"
#include "satellite_screen.h"
#include "sstv_screen.h"
#include "calibration.h"
#include "freq_cal_screen.h"
#include "lock_screen.h"
#include "last_heard_screen.h"
#include "sms_screen.h"
#include "key_settings.h"
#include "menus.h"
#include "lockouts.h"

#define TIMEZONE_UTC      64   // timezone: lower 7 bits, quarters of an hour from UTC - 64
#define TIMEZONE_LOCAL    0x80 // timezone: show the local time
#define TIMEZONE_MIN      (TIMEZONE_UTC - (12 * 4))
#define TIMEZONE_MAX      (TIMEZONE_UTC + (14 * 4))
#define BACKLIGHT_STEP    10
#define BACKLIGHT_MAX_OFF 100

/* Display options */

// The "off" brightness stays under the day and night ones (menuDisplayOptions.c checkMinBacklightValue())
static void brightness_changed(void)
{
    int8_t *off = &settings.display_backlight_percentage_off;
    int8_t lowest = MIN(settings.display_backlight_percentage[0], settings.display_backlight_percentage[1]);

    if (*off >= lowest) {
        *off = (int8_t)((lowest > 0) ? (lowest - 1) : 0);
    }
    display_apply_brightness();
}

static const ui_number_t brightness_day = {
    .value = &settings.display_backlight_percentage[0],
    .is_signed = true,
    .min = 1,
    .max = 100,
    .step = BACKLIGHT_STEP,
    .small_below = BACKLIGHT_STEP,
    .unit = "%",
    .changed = brightness_changed,
};

static const ui_number_t brightness_night = {
    .value = &settings.display_backlight_percentage[1],
    .is_signed = true,
    .min = 1,
    .max = 100,
    .step = BACKLIGHT_STEP,
    .small_below = BACKLIGHT_STEP,
    .unit = "%",
    .changed = brightness_changed,
};

static const ui_number_t brightness_off = {
    .value = &settings.display_backlight_percentage_off,
    .is_signed = true,
    .min = 0,
    .max = BACKLIGHT_MAX_OFF,
    .step = BACKLIGHT_STEP,
    .small_below = BACKLIGHT_STEP,
    .unit = "%",
    .changed = brightness_changed,
};

// The menus' font size (extra_options_font_size()): Normal or Large. The lists change size at once
// (list_view.c list_view_rows_shown(): fewer, taller rows), for reading the menus from farther away
static void font_size_format(char *buffer, size_t size)
{
    static const text_id_t names[] = {TEXT_FONT_SIZE_NORMAL, TEXT_FONT_SIZE_LARGE};

    snprintf(buffer, size, "%s", text(names[extra_options_font_size()]));
}

static void font_size_change(int direction, uint8_t modifiers)
{
    int value = CLAMP((int)extra_options_font_size() + direction, EXTRA_OPTION_FONT_SIZE_NORMAL,
                      EXTRA_OPTION_FONT_SIZE_LARGE);

    (void)modifiers;
    extra_options_set_font_size((uint8_t)value);
}

static const ui_custom_t font_size = {
    .format = font_size_format,
    .change = font_size_change,
};

static const text_id_t backlight_modes[SETTINGS_BACKLIGHT_MODES] = {TEXT_AUTO, TEXT_SQUELCH, TEXT_MANUAL, TEXT_BUTTONS};

static const ui_choice_t backlight_mode = {
    .value = &settings.backlight_mode,
    .options = backlight_modes,
    .count = SETTINGS_BACKLIGHT_MODES,
};

static const ui_number_t backlight_timeout = {
    .value = &settings.backlight_timeout,
    .min = 0,
    .max = 30,
    .step = 5,
    .unit = "s",
    .zero_is_off = true,
};

static const ui_bit_t auto_night = {
    .word = &settings.bitfield_options,
    .mask = SETTINGS_BIT_AUTO_NIGHT,
};

static const ui_bit_t leds = {
    .word = &settings.bitfield_options,
    .mask = SETTINGS_BIT_ALL_LEDS_DISABLED,
    .inverted = true,
};

// "+hh:mm" from UTC (menuDisplayOptions.c)
static void timezone_format(char *buffer, size_t size)
{
    int quarters = (settings.timezone & ~TIMEZONE_LOCAL) - TIMEZONE_UTC;
    int minutes = ((quarters < 0) ? -quarters : quarters) * 15;

    snprintf(buffer, size, "%c%u:%02u", ((quarters < 0) ? '-' : '+'), minutes / 60, minutes % 60);
}

// An hour a step, a quarter with SK2 held
static void timezone_change(int direction, uint8_t modifiers)
{
    int value = (settings.timezone & ~TIMEZONE_LOCAL) + (direction * ((modifiers & UI_MODIFIER_SK2) ? 1 : 4));

    value = CLAMP(value, TIMEZONE_MIN, TIMEZONE_MAX);
    settings.timezone = (uint8_t)((settings.timezone & TIMEZONE_LOCAL) | value);
}

static const ui_custom_t timezone = {
    .format = timezone_format,
    .change = timezone_change,
};

static void auto_timezone_format(char *buffer, size_t size)
{
    snprintf(buffer, size, "%s", text(extra_option(EXTRA_OPTION_AUTO_TIMEZONE) ? TEXT_ON : TEXT_OFF));
}

static void auto_timezone_change(int direction, uint8_t modifiers)
{
    (void)modifiers;
    extra_option_set(EXTRA_OPTION_AUTO_TIMEZONE, direction > 0);
}

static const ui_custom_t auto_timezone = {
    .format = auto_timezone_format,
    .change = auto_timezone_change,
    .is_bool = true,
};

static void time_shown_format(char *buffer, size_t size)
{
    snprintf(buffer, size, "%s", text((settings.timezone & TIMEZONE_LOCAL) ? TEXT_LOCAL : TEXT_UTC));
}

static void time_shown_change(int direction, uint8_t modifiers)
{
    (void)modifiers;
    settings.timezone = (direction > 0) ? (settings.timezone | TIMEZONE_LOCAL) : (settings.timezone & ~TIMEZONE_LOCAL);
}

static const ui_custom_t time_shown = {
    .format = time_shown_format,
    .change = time_shown_change,
};

// The themes (theme.h: the built-in ones and the user's, their names in the language shown), then auto (light by
// day): display.c
static void theme_format(char *buffer, size_t size)
{
    uint8_t choice = display_theme_choice();

    if (choice == THEME_ID_AUTO) {
        snprintf(buffer, size, "%s", text(TEXT_AUTO));
    } else {
        theme_name(choice, buffer, (uint32_t)size);
    }
}

static void theme_change(int direction, uint8_t modifiers)
{
    (void)modifiers;
    display_theme_step(direction);
}

static const ui_custom_t theme_item = {
    .format = theme_format,
    .change = theme_change,
};

// The DMR caller's city and state on its panel (extra_options.h; the country is always there)
static void caller_place_format(char *buffer, size_t size)
{
    snprintf(buffer, size, "%s", text(extra_option(EXTRA_OPTION_HIDE_CALLER_PLACE) ? TEXT_OFF : TEXT_ON));
}

static void caller_place_change(int direction, uint8_t modifiers)
{
    (void)modifiers;
    extra_option_set(EXTRA_OPTION_HIDE_CALLER_PLACE, direction < 0);
}

static const ui_custom_t caller_place = {
    .format = caller_place_format,
    .change = caller_place_change,
    .is_bool = true,
};

// The green LED's flash while nothing is heard (extra_options.h, #415)
static void standby_led_format(char *buffer, size_t size)
{
    snprintf(buffer, size, "%s", text(extra_option(EXTRA_OPTION_STANDBY_LED) ? TEXT_ON : TEXT_OFF));
}

static void standby_led_change(int direction, uint8_t modifiers)
{
    (void)modifiers;
    extra_option_set(EXTRA_OPTION_STANDBY_LED, direction > 0);
}

static const ui_custom_t standby_led = {
    .format = standby_led_format,
    .change = standby_led_change,
    .is_bool = true,
};

// P25 callers looked up in the DMR IDs and contacts, or shown by their ID (extra_options.h, #126)
static void p25_lookup_format(char *buffer, size_t size)
{
    snprintf(buffer, size, "%s", text(extra_option(EXTRA_OPTION_NO_P25_ID_LOOKUP) ? TEXT_OFF : TEXT_ON));
}

static void p25_lookup_change(int direction, uint8_t modifiers)
{
    (void)modifiers;
    extra_option_set(EXTRA_OPTION_NO_P25_ID_LOOKUP, direction < 0);
}

static const ui_custom_t p25_lookup = {
    .format = p25_lookup_format,
    .change = p25_lookup_change,
    .is_bool = true,
};

static void recent_callers_format(char *buffer, size_t size)
{
    snprintf(buffer, size, "%s", text(extra_option(EXTRA_OPTION_HIDE_RECENT_CALLERS) ? TEXT_OFF : TEXT_ON));
}

static void recent_callers_change(int direction, uint8_t modifiers)
{
    (void)modifiers;
    extra_option_set(EXTRA_OPTION_HIDE_RECENT_CALLERS, direction < 0);
}

static const ui_custom_t recent_callers = {
    .format = recent_callers_format,
    .change = recent_callers_change,
    .is_bool = true,
};

static void show_distance_format(char *buffer, size_t size)
{
    snprintf(buffer, size, "%s", text(extra_option(EXTRA_OPTION_SHOW_CHANNEL_DIST) ? TEXT_ON : TEXT_OFF));
}

static void show_distance_change(int direction, uint8_t modifiers)
{
    (void)modifiers;
    extra_option_set(EXTRA_OPTION_SHOW_CHANNEL_DIST, direction > 0);
}

static const ui_custom_t show_distance = {
    .format = show_distance_format,
    .change = show_distance_change,
    .is_bool = true,
};

// The radio's own GPS position (degrees, minutes, seconds) on the home screens and while transmitting
static void own_position_format(char *buffer, size_t size)
{
    snprintf(buffer, size, "%s", text(extra_option(EXTRA_OPTION_OWN_POSITION) ? TEXT_ON : TEXT_OFF));
}

static void own_position_change(int direction, uint8_t modifiers)
{
    (void)modifiers;
    extra_option_set(EXTRA_OPTION_OWN_POSITION, direction > 0);
}

static const ui_custom_t own_position = {
    .format = own_position_format,
    .change = own_position_change,
    .is_bool = true,
};

// Channels with only their name (and zone, talk group...), without the RX / TX frequencies: Off, in Dual Watch only
// (the single channel screen has room for them, #252), or All (the channel screen too). The VFO keeps its own
// frequency: there is nothing to tune without it.
enum { HIDE_FREQUENCY_OFF, HIDE_FREQUENCY_DUAL_WATCH, HIDE_FREQUENCY_ALL };

static int hide_frequency_get(void)
{
    return extra_option(EXTRA_OPTION_HIDE_FREQUENCY)      ? HIDE_FREQUENCY_ALL
           : extra_option(EXTRA_OPTION_HIDE_FREQUENCY_DW) ? HIDE_FREQUENCY_DUAL_WATCH
                                                          : HIDE_FREQUENCY_OFF;
}

static void hide_frequency_format(char *buffer, size_t size)
{
    static const text_id_t names[] = {TEXT_OFF, TEXT_DUAL_WATCH, TEXT_ALL};

    snprintf(buffer, size, "%s", text(names[hide_frequency_get()]));
}

static void hide_frequency_change(int direction, uint8_t modifiers)
{
    int value = CLAMP(hide_frequency_get() + direction, HIDE_FREQUENCY_OFF, HIDE_FREQUENCY_ALL);
    extra_options_block_t block;

    (void)modifiers;
    extra_options_get_block(&block); // both bits, one flash write
    block.bits &= ~(EXTRA_OPTION_HIDE_FREQUENCY | EXTRA_OPTION_HIDE_FREQUENCY_DW);
    block.bits |= (value == HIDE_FREQUENCY_ALL)          ? EXTRA_OPTION_HIDE_FREQUENCY
                  : (value == HIDE_FREQUENCY_DUAL_WATCH) ? EXTRA_OPTION_HIDE_FREQUENCY_DW
                                                         : 0;
    extra_options_set_block(&block);
}

static const ui_custom_t hide_frequency = {
    .format = hide_frequency_format,
    .change = hide_frequency_change,
};

// The display style (extra_options.h, #368): Colour, or Classic (the controls as up to 0.11: today the S meter)
static void style_format(char *buffer, size_t size)
{
    snprintf(buffer, size, "%s", text(extra_option(EXTRA_OPTION_STYLE_CLASSIC) ? TEXT_STYLE_CLASSIC : TEXT_STYLE_COLOUR));
}

static void style_change(int direction, uint8_t modifiers)
{
    (void)modifiers;
    extra_option_set(EXTRA_OPTION_STYLE_CLASSIC, direction > 0);
}

static const ui_custom_t style = {
    .format = style_format,
    .change = style_change,
};

static const ui_item_t display_options_items[] = {
    {TEXT_BRIGHTNESS, ICONS_COUNT, UI_ITEM_NUMBER, &brightness_day, NULL},
    {TEXT_BRIGHTNESS_NIGHT, ICONS_COUNT, UI_ITEM_NUMBER, &brightness_night, NULL},
    {TEXT_BRIGHTNESS_OFF, ICONS_COUNT, UI_ITEM_NUMBER, &brightness_off, NULL},
    {TEXT_MODE, ICONS_COUNT, UI_ITEM_CHOICE, &backlight_mode, NULL},
    {TEXT_BACKLIGHT_TIMEOUT, ICONS_COUNT, UI_ITEM_NUMBER, &backlight_timeout, NULL},
    {TEXT_AUTO_NIGHT, ICONS_COUNT, UI_ITEM_BIT, &auto_night, NULL},
    {TEXT_LEDS, ICONS_COUNT, UI_ITEM_BIT, &leds, NULL},
    {TEXT_STANDBY_LED, ICONS_COUNT, UI_ITEM_CUSTOM, &standby_led, NULL},
    {TEXT_AUTO_TIMEZONE, ICONS_COUNT, UI_ITEM_CUSTOM, &auto_timezone, NULL},
    {TEXT_TIMEZONE, ICONS_COUNT, UI_ITEM_CUSTOM, &timezone, NULL},
    {TEXT_TIME, ICONS_COUNT, UI_ITEM_CUSTOM, &time_shown, NULL},
    {TEXT_CALLER_PLACE, ICONS_COUNT, UI_ITEM_CUSTOM, &caller_place, NULL},
    {TEXT_P25_ID_LOOKUP, ICONS_COUNT, UI_ITEM_CUSTOM, &p25_lookup, NULL},
    {TEXT_SHOW_RECENT_CALLERS, ICONS_COUNT, UI_ITEM_CUSTOM, &recent_callers, NULL},
    {TEXT_SHOW_DISTANCE, ICONS_COUNT, UI_ITEM_CUSTOM, &show_distance, NULL},
    {TEXT_OWN_POSITION, ICONS_COUNT, UI_ITEM_CUSTOM, &own_position, NULL},
    {TEXT_HIDE_FREQUENCY, ICONS_COUNT, UI_ITEM_CUSTOM, &hide_frequency, NULL},
    {TEXT_STYLE, ICONS_COUNT, UI_ITEM_CUSTOM, &style, NULL},
    {TEXT_FONT_SIZE, ICONS_COUNT, UI_ITEM_CUSTOM, &font_size, NULL},
    {TEXT_THEME, ICONS_COUNT, UI_ITEM_CUSTOM, &theme_item, NULL},
};

static const ui_list_t display_options = {
    .title = TEXT_DISPLAY_OPTIONS,
    .items = display_options_items,
    .count = sizeof(display_options_items) / sizeof(display_options_items[0]),
};

/* Language: English and the language files written by the CPS (language.c), each named in its own language */

static void language_format(char *buffer, size_t size)
{
    snprintf(buffer, size, "%s", language_name(language_get()));
}

static void language_change(int direction, uint8_t modifiers)
{
    uint8_t language = language_get();
    uint8_t count = language_count();

    (void)modifiers;
    if (direction > 0) {
        language = (language + 1) % count;
    } else {
        language = (language == 0) ? (count - 1) : (language - 1);
    }
    language_set(language);
}

static const ui_custom_t language = {
    .format = language_format,
    .change = language_change,
};

/* Options */

static const ui_item_t options_items[] = {
    {TEXT_GENERAL_OPTIONS, ICONS_SLIDERS, UI_ITEM_LIST, &general_options, NULL},
    {TEXT_RADIO_OPTIONS, ICONS_TX, UI_ITEM_LIST, &radio_options, NULL},
    {TEXT_DISPLAY_OPTIONS, ICONS_DISPLAY, UI_ITEM_LIST, &display_options, NULL},
    {TEXT_SOUND_OPTIONS, ICONS_SOUND, UI_ITEM_LIST, &sound_options, NULL},
    {TEXT_KEY_SETTINGS, ICONS_KEYPAD, UI_ITEM_SCREEN, &key_settings_screen, (void *)1},
    {TEXT_LANGUAGE_MENU, ICONS_LANGUAGE, UI_ITEM_CUSTOM, &language, NULL}, // "Language" in every language
    {TEXT_CALIBRATION, ICONS_WRENCH, UI_ITEM_SCREEN, &calibration_screen, NULL},
    {TEXT_FREQ_CAL, ICONS_WRENCH, UI_ITEM_SCREEN, &freq_cal_screen, (void *)1},
};

static const ui_list_t options = {
    .title = TEXT_OPTIONS,
    .items = options_items,
    .count = sizeof(options_items) / sizeof(options_items[0]),
};

/* Main menu */

// * locks the keypad, # switches the PTT lock (menuDisplayMenuList.c)
static bool main_menu_keys(const ui_event_t *ev)
{
    if ((ev->type != UI_EVENT_KEY_RELEASE) || ev->long_press) {
        return false;
    }
    if (ev->key == UI_KEY_STAR) {
        lock_screen_lock(true, lock_screen_is_ptt_locked());
        return true;
    }
    if (ev->key == UI_KEY_HASH) {
        lock_screen_lock(lock_screen_is_keypad_locked(), !lock_screen_is_ptt_locked());
        return true;
    }
    return false;
}

// The main menu, the ones used most first (a page: 7 rows); the quick keys find them by these names
enum {
    MAIN_ZONE,
    MAIN_CONTACTS,
    MAIN_LAST_HEARD,
    MAIN_SMS,
    MAIN_OPTIONS,
    MAIN_RSSI,
    MAIN_FREQ_DETECT,
    MAIN_FM_RADIO,
    MAIN_GPS,
    MAIN_APRS,
    MAIN_SATELLITE,
    MAIN_SSTV,
    MAIN_RADIO_INFO,
    MAIN_FIRMWARE_INFO,
    MAIN_SCAN_LOCKOUTS,
    MAIN_ITEMS
};

static const ui_item_t main_menu_items[MAIN_ITEMS] = {
    [MAIN_ZONE] = {TEXT_ZONE, ICONS_ZONE, UI_ITEM_SCREEN, &pick_list_screen, (void *)&zone_list},
    [MAIN_CONTACTS] = {TEXT_CONTACTS, ICONS_TALKGROUP, UI_ITEM_LIST, &contacts_menu, NULL},
    [MAIN_LAST_HEARD] = {TEXT_LAST_HEARD, ICONS_HISTORY, UI_ITEM_SCREEN, &last_heard_screen, NULL},
    [MAIN_SMS] = {TEXT_SMS, ICONS_MAIL, UI_ITEM_CUSTOM, &sms_menu_entry, NULL},
    [MAIN_OPTIONS] = {TEXT_OPTIONS, ICONS_SETTINGS, UI_ITEM_LIST, &options, NULL},
    [MAIN_RSSI] = {TEXT_RSSI, ICONS_SIGNAL, UI_ITEM_SCREEN, &rssi_screen, NULL},
    [MAIN_FREQ_DETECT] = {TEXT_FREQ_DETECT, ICONS_SCAN, UI_ITEM_SCREEN, &detect_screen, (void *)1},
    [MAIN_FM_RADIO] = {TEXT_FM_RADIO, ICONS_FM_RADIO, UI_ITEM_SCREEN, &fm_radio_screen, NULL},
    [MAIN_GPS] = {TEXT_GPS, ICONS_LOCATION, UI_ITEM_SCREEN, &gps_screen, NULL},
    [MAIN_APRS] = {TEXT_APRS, ICONS_APRS, UI_ITEM_LIST, &aprs_menu, NULL},
    [MAIN_SATELLITE] = {TEXT_SATELLITE, ICONS_SATELLITE, UI_ITEM_SCREEN, &satellite_screen, NULL},
    [MAIN_SSTV] = {TEXT_SSTV, ICONS_IMAGE, UI_ITEM_SCREEN, &sstv_screen, NULL},
    [MAIN_RADIO_INFO] = {TEXT_RADIO_INFO, ICONS_RADIO_INFO, UI_ITEM_SCREEN, &radio_info_screen, NULL},
    [MAIN_FIRMWARE_INFO] = {TEXT_FIRMWARE_INFO, ICONS_INFO, UI_ITEM_SCREEN, &firmware_info_screen, NULL},
    [MAIN_SCAN_LOCKOUTS] = {TEXT_SCAN_LOCKOUTS, ICONS_SCAN, UI_ITEM_SCREEN, &pick_list_screen, (void *)&lockouts_list},
};

const ui_list_t main_menu = {
    .title = TEXT_MENU,
    .items = main_menu_items,
    .count = sizeof(main_menu_items) / sizeof(main_menu_items[0]),
    .keys = main_menu_keys,
};

// The quick keys store the menus with the main firmware's numbers (menuSystem.h MENU_SCREENS), as the CPS knows them
// The channel details are on the channel grid of the channel and VFO screens (channel_actions.c), not the main menu
static const ui_item_t channel_details_item = {TEXT_CHANNEL_DETAILS, ICONS_CHANNEL, UI_ITEM_SCREEN,
                                               &channel_details_screen, NULL};

static const struct {
    uint8_t menu;
    const ui_item_t *item;
} quick_menus[] = {
    {1, &main_menu_items[MAIN_CONTACTS]},
    {2, &main_menu_items[MAIN_ZONE]},
    {3, &main_menu_items[MAIN_RADIO_INFO]},
    {4, &main_menu_items[MAIN_RSSI]},
    {5, &main_menu_items[MAIN_LAST_HEARD]},
    {6, &main_menu_items[MAIN_OPTIONS]},
    {7, &options_items[0]},
    {8, &options_items[1]},
    {9, &options_items[2]},
    {10, &options_items[3]},
    {11, &main_menu_items[MAIN_SATELLITE]},
    {12, &main_menu_items[MAIN_GPS]},
    {19, &options_items[6]},
    {23, &channel_details_item},
    {24, &main_menu_items[MAIN_FIRMWARE_INFO]},
    {25, &aprs_menu_items[APRS_MENU_OPTIONS]}, // "APRS options", in the APRS menu since #684
    {26, &main_menu_items[MAIN_FM_RADIO]}, // 20, the theme: not here (the design's colours)
};

const ui_item_t *menus_quick_item(int menu)
{
    for (size_t i = 0; i < (sizeof(quick_menus) / sizeof(quick_menus[0])); i++) {
        if (quick_menus[i].menu == menu) {
            return quick_menus[i].item;
        }
    }
    return NULL;
}

int menus_quick_id(const ui_item_t *item)
{
    for (size_t i = 0; i < (sizeof(quick_menus) / sizeof(quick_menus[0])); i++) {
        if (quick_menus[i].item == item) {
            return quick_menus[i].menu;
        }
    }
    return -1;
}
