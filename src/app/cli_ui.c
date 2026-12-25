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
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDER AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES,
 * INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
 * SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY,
 * WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

/*
 * OpenDMR, the cable command line's commands of the UI and the channel (cli.h, docs/cli.md): keys, the
 * knob, the PTT, the VFO's or channel's values set, a redraw, a notice; the state groups "ui" and "channel".
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "ui.h"
#include "list_screen.h"
#include "codeplug.h"
#include "codeplug_text.h"
#include "tones.h"
#include "radio.h"
#include "tx_target.h"
#include "settings.h"
#include "channel_screen.h"
#include "vfo_screen.h"
#include "channel_grid.h"
#include "channel_value.h"
#include "menus.h"
#include "key_settings.h"
#include "dual_watch.h"
#include "power.h"
#include "idle.h"
#include "input.h"
#include "cli.h"

/* ---- The state ---- */

// The screens with a name in the state (the others: "other")
extern const ui_screen_t channel_screen, vfo_screen, dual_watch_screen, channel_details_screen, fm_radio_screen,
    gps_screen, rssi_screen, satellite_screen, last_heard_screen, number_entry_screen, pin_screen, cps_screen,
    hotspot_screen, message_box_screen, calibration_screen, freq_cal_screen, ident_screen, freq_entry_screen;

static const struct {
    const ui_screen_t *screen;
    const char *name;
} SCREENS[] = {
    {&channel_screen, "channel"},
    {&vfo_screen, "vfo"},
    {&list_screen, "list"},
    {&pick_list_screen, "pick_list"},
    {&dual_watch_screen, "dual_watch"},
    {&channel_details_screen, "channel_details"},
    {&channel_grid_screen, "channel_grid"},
    {&channel_value_screen, "channel_value"},
    {&fm_radio_screen, "fm_radio"},
    {&gps_screen, "gps"},
    {&rssi_screen, "rssi"},
    {&satellite_screen, "satellite"},
    {&last_heard_screen, "last_heard"},
    {&number_entry_screen, "number_entry"},
    {&freq_entry_screen, "freq_entry"},
    {&pin_screen, "pin"},
    {&cps_screen, "cps"},
    {&hotspot_screen, "hotspot"},
    {&key_settings_screen, "key_settings"},
    {&message_box_screen, "message_box"},
    {&calibration_screen, "calibration"},
    {&freq_cal_screen, "freq_cal"},
    {&ident_screen, "ident"},
    {&firmware_info_screen, "firmware_info"},
    {&radio_info_screen, "radio_info"},
};

static const char *const SCAN_STATES[] = {"off", "on", "paused"}; // paused: standing on a signal

// "ui": the screen on top (a list's own lines: title, sel, count, row, value) and the home screen
static void state_ui(cli_out_t *out)
{
    const ui_screen_t *top = ui_top_screen();
    const char *screen = "other";
    char buffer[96];

    for (size_t i = 0; i < (sizeof(SCREENS) / sizeof(SCREENS[0])); i++) {
        if (SCREENS[i].screen == top) {
            screen = SCREENS[i].name;
        }
    }
    if (!ui_list_describe(buffer, sizeof(buffer)) && !key_settings_describe(buffer, sizeof(buffer)) &&
        !channel_grid_describe(buffer, sizeof(buffer))) {
        buffer[0] = '\0';
    }
    cli_put(out, "screen", "%s", screen);
    cli_lines(out, buffer); // a list's own key=value lines
    cli_put(out, "home", "%s", vfo_screen_is_home() ? "vfo" : "channel");
}

// A tone as "set" takes it: none, 88.5, D023N, D023I
static void tone_text(uint16_t tone, char *out, size_t size)
{
    if (tone == CODEPLUG_CSS_NONE) {
        snprintf(out, size, "none");
    } else if (tone & TONES_DCS) {
        snprintf(out, size, "D%03X%c", (unsigned)(tone & TONES_DCS_CODE), (tone & TONES_DCS_INVERTED) ? 'I' : 'N');
    } else {
        snprintf(out, size, "%u.%u", (unsigned)(tone / 10), (unsigned)(tone % 10));
    }
}

// The channel the radio is on (the key changes in it): its frequencies, name and its mode's values
static void put_on_air(cli_out_t *out, const codeplug_channel_t *r)
{
    char a[16];
    char b[16];

    cli_put(out, "on_rx", "%lu", (unsigned long)r->rx_freq);
    cli_put(out, "on_tx", "%lu", (unsigned long)r->tx_freq);
    codeplug_text_name(r->name, CODEPLUG_NAME_LENGTH, a, sizeof(a));
    cli_put(out, "on_name", "%s", a);
    switch (r->mode) {
        case CODEPLUG_MODE_DMR:
            cli_put(out, "on_mode", "DMR cc=%u", (unsigned)codeplug_colour_code(r));
            break;
        case CODEPLUG_MODE_P25:
            codeplug_text_nac(codeplug_p25_nac(r), a, sizeof(a));
            cli_put(out, "on_mode", "P25 %s", a); // "NAC 293"
            break;
        case CODEPLUG_MODE_NXDN:
            cli_put(out, "on_mode", "NXDN ran=%u rate=%s", (unsigned)codeplug_nxdn_ran(r),
                    codeplug_channel_nxdn96(r) ? "96" : "48");
            break;
        case CODEPLUG_MODE_M17:
            cli_put(out, "on_mode", "M17 can=%u", (unsigned)codeplug_m17_can(r));
            break;
        case CODEPLUG_MODE_YSF:
            cli_put(out, "on_mode", "YSF dgid=%u rate=%s", (unsigned)codeplug_ysf_dgid(r),
                    codeplug_channel_ysf_vw(r) ? "vw" : "dn");
            break;
        default:
            tone_text(r->rx_tone, a, sizeof(a));
            tone_text(r->tx_tone, b, sizeof(b));
            cli_put(out, "on_mode", "%s rx_tone=%s tx_tone=%s", codeplug_mode_name(r->mode), a, b);
            break;
    }
}

// "channel": the VFO or the channel shown (as stored), the values in use, the channel on the air
static void state_channel(cli_out_t *out)
{
    char buffer[32];

    if (vfo_screen_is_home()) {
        const codeplug_channel_t *v = vfo_screen_vfo(vfo_screen_current());

        cli_put(out, "vfo", "%c", (vfo_screen_current() == 0) ? 'A' : 'B');
        cli_put(out, "rx", "%lu", (unsigned long)v->rx_freq);
        cli_put(out, "tx", "%lu", (unsigned long)v->tx_freq);
        cli_put(out, "mode", "%s", codeplug_mode_name(v->mode));
        cli_put(out, "scan", "%s", SCAN_STATES[vfo_screen_scanning()]);
    } else {
        codeplug_channel_t c;
        int number = channel_screen_channel;

        cli_put(out, "channel", "%d", number);
        if (codeplug_get_channel(number, &c)) {
            codeplug_text_name(c.name, CODEPLUG_NAME_LENGTH, buffer, sizeof(buffer));
            cli_put(out, "name", "%s", buffer);
            cli_put(out, "rx", "%lu", (unsigned long)c.rx_freq);
            cli_put(out, "tx", "%lu", (unsigned long)c.tx_freq);
            cli_put(out, "mode", "%s", codeplug_mode_name(c.mode));
        }
        cli_put(out, "zone", "%d", (int)settings.current_zone);
        cli_put(out, "scan", "%s", SCAN_STATES[channel_screen_scanning()]);
    }

    codeplug_channel_t r; // what the radio is on (the key changes and the timeslot of tx_target.c in it)

    if (radio_get_channel(&r)) {
        tx_target_t target;

        tx_target_get(&r, &target);
        cli_put(out, "use", "mode=%s ts=%d sql=%u power=%u bw=%s tg=%lu", codeplug_mode_name(r.mode),
                 (r.flag2 & 0x40) ? 2 : 1, (unsigned)r.sql, (unsigned)r.libre_dmr_power,
                 (r.flag4 & 0x02) ? "25" : "12.5", (unsigned long)target.id);
        put_on_air(out, &r);
    }
}

// "dual": on, its paths (A / B for the VFOs, else the channel's number), the selected one and the one on the radio
// (1 / 2), its state (watching, checking, receiving, hang)
static void put_path(cli_out_t *out, const char *key, int16_t ref)
{
    if (ref < 0) {
        cli_put(out, key, "%c", (ref == -2) ? 'B' : 'A');
    } else {
        cli_put(out, key, "%d", (int)ref);
    }
}

static void state_dual(cli_out_t *out)
{
    dual_watch_info_t info;

    dual_watch_info(&info);
    cli_put(out, "dual", "%s", info.on ? "on" : "off");
    put_path(out, "dual_path1", info.path[0]);
    put_path(out, "dual_path2", info.path[1]);
    cli_put(out, "dual_selected", "%d", info.selected + 1);
    cli_put(out, "dual_current", "%d", info.current + 1);
    cli_put(out, "dual_tx", "%d", info.tx + 1);
    cli_put(out, "dual_state", "%s", info.state);
}

const cli_state_t cli_ui_states[] = {
    {"ui", state_ui},
    {"channel", state_channel},
    {"dual", state_dual},
    {NULL, NULL},
};

/* ---- Keys, the knob, the PTT ---- */

#define KIND_PRESS   0
#define KIND_LONG    1
#define KIND_RELEASE 3
#define KIND_CLICK   4 // a press and its release
#define KIND_HELD    5 // a press, held long, released

static const char *const KEY_NAMES[UI_KEY_COUNT] = {"green", "3",   "2",   "1",    "left", "6",  "5",
                                                    "4",     "right", "9", "8",    "7",    "red", "hash",
                                                    "0",     "star", "up", "down", "sk1",  "sk2", "ptt"};

// A key event into the UI queue, as the keypad task gives it
static bool key_event(uint8_t key, int kind, uint8_t modifiers)
{
    ui_event_t ev = {.key = key, .modifiers = modifiers};

    if ((kind == KIND_PRESS) || (kind == KIND_LONG) || (kind == KIND_RELEASE)) {
        ev.type = (kind == KIND_PRESS) ? UI_EVENT_KEY_PRESS
                                       : ((kind == KIND_LONG) ? UI_EVENT_KEY_LONG : UI_EVENT_KEY_RELEASE);
        ev.long_press = (kind == KIND_LONG);
        return ui_post(&ev);
    }
    ev.type = UI_EVENT_KEY_PRESS;
    bool ok = ui_post(&ev);

    if (kind == KIND_HELD) {
        ev.type = UI_EVENT_KEY_LONG;
        ok = ui_post(&ev) && ok;
    }
    ev.type = UI_EVENT_KEY_RELEASE;
    ev.long_press = (kind == KIND_HELD);
    return ui_post(&ev) && ok;
}

static void reply_posted(cli_out_t *out, bool ok)
{
    if (ok) {
        cli_ok(out);
    } else {
        cli_error(out, "busy"); // the UI queue full
    }
}

// key NAME[+NAME] [press|release|long]: "sk1+star" is star with SK1 held
static void run_key(cli_args_t *args, cli_out_t *out)
{
    static const char *const KINDS[] = {"press", "long", "", "release"};
    char name[16];
    uint8_t modifiers = 0;
    int kind = KIND_CLICK;

    if ((args->count < 1) || (args->count > 2)) {
        cli_error(out, "args");
        return;
    }
    snprintf(name, sizeof(name), "%s", args->word[0]);
    char *key = name;
    char *plus = strchr(name, '+');

    if (plus) {
        *plus = '\0';
        modifiers = (strcmp(name, "sk1") == 0) ? UI_MODIFIER_SK1 : ((strcmp(name, "sk2") == 0) ? UI_MODIFIER_SK2 : 0);
        if (!modifiers) {
            cli_error(out, "%s", args->word[0]);
            return;
        }
        key = plus + 1;
    }
    if (args->count == 2) {
        kind = -1;
        for (int k = 0; k < 4; k++) {
            if (KINDS[k][0] && (strcmp(args->word[1], KINDS[k]) == 0)) {
                kind = (k == KIND_LONG) ? KIND_HELD : k;
            }
        }
        if (kind < 0) {
            cli_error(out, "%s", args->word[1]);
            return;
        }
    }
    for (uint8_t k = 0; k < UI_KEY_COUNT; k++) {
        if (strcmp(key, KEY_NAMES[k]) == 0) {
            reply_posted(out, key_event(k, kind, modifiers));
            return;
        }
    }
    cli_error(out, "%s", args->word[0]);
}

static void run_knob(cli_args_t *args, cli_out_t *out)
{
    int32_t steps;

    if ((args->count != 1) || !cli_number(out, args->word[0], -100, 100, &steps)) {
        if (args->count != 1) {
            cli_error(out, "args");
        }
        return;
    }
    ui_event_t ev = {.type = UI_EVENT_ROTARY, .steps = (int8_t)steps};

    reply_posted(out, ui_post(&ev));
}

static void run_ptt(cli_args_t *args, cli_out_t *out)
{
    const char *word = (args->count == 1) ? args->word[0] : "";

    // the input task's scan, as the PTT itself; "off" ends a "press" there too (its release then comes from the scan)
    if ((strcmp(word, "press") == 0) || (strcmp(word, "release") == 0) ||
        ((strcmp(word, "off") == 0) && input_cable_keys)) {
        input_cable_keys = (word[0] == 'p') ? (1UL << UI_KEY_PTT) : 0;
        cli_ok(out);
        return;
    }
    if ((args->count != 1) || ((strcmp(args->word[0], "on") != 0) && (strcmp(args->word[0], "off") != 0))) {
        cli_error(out, "args");
        return;
    }
    reply_posted(out, key_event(UI_KEY_PTT, (strcmp(args->word[0], "on") == 0) ? KIND_PRESS : KIND_RELEASE, 0));
}

// power off: the input task saves as at power off and goes dark (the knob is on: the power stays on). Refused while
// transmitting; one that starts before the input task gets to it is ended there
static void run_power_off(cli_args_t *args, cli_out_t *out)
{
    (void)args;
    if (radio_is_transmitting()) {
        cli_error(out, "refused");
        return;
    }
    power_off_request();
    cli_ok(out);
}

// sleep: the auto sleep now (the input task at its next second check); a key or the knob wakes the radio, a "key" from
// the cable too
static void run_sleep(cli_args_t *args, cli_out_t *out)
{
    (void)args;
    idle_sleep_now();
    cli_ok(out);
}

// The screen drawn again: a screenshot asks for a strip (framebuffer.h fb_capture_strip()), then this
static void run_redraw(cli_args_t *args, cli_out_t *out)
{
    ui_event_t ev = {.type = UI_EVENT_DATA, .what = UI_DATA_SIGNAL};

    (void)args;
    ui_redraw(); // whatever the screen on top does with the event
    reply_posted(out, ui_post(&ev));
}

// notice LINE1 [LINE2] [KIND] [SECONDS]: text ids (text.h), KIND info / tx / ok / error / mail / lock
static void run_notice(cli_args_t *args, cli_out_t *out)
{
    static const char *const KINDS[] = {"info", "tx", "ok", "error", "mail", "lock"};
    int32_t line1;
    int32_t line2 = TEXT_COUNT; // none
    int32_t seconds = 3;
    int kind = 0;

    if ((args->count < 1) || (args->count > 4)) {
        cli_error(out, "args");
        return;
    }
    if (!cli_number(out, args->word[0], 0, 0xFFFF, &line1) ||
        ((args->count > 1) && !cli_number(out, args->word[1], 0, 0xFFFF, &line2)) ||
        ((args->count > 3) && !cli_number(out, args->word[3], 1, 600, &seconds))) {
        return;
    }
    if (args->count > 2) {
        kind = -1;
        for (int k = 0; k < (int)(sizeof(KINDS) / sizeof(KINDS[0])); k++) {
            if (strcmp(args->word[2], KINDS[k]) == 0) {
                kind = k;
            }
        }
        if (kind < 0) {
            cli_error(out, "%s", args->word[2]);
            return;
        }
    }
    reply_posted(out, ui_notify((text_id_t)line1, (text_id_t)line2, (ui_notice_kind_t)kind, 1000u * (uint32_t)seconds));
}

/* ---- set: the VFO's or the channel's values ---- */

#define SET_RX      0x0001
#define SET_TX      0x0002
#define SET_MODE    0x0004
#define SET_TS      0x0008
#define SET_COLOUR  0x0010 // cc, nac, ran, can, dgid: the mode's (one byte for all)
#define SET_RX_TONE 0x0020
#define SET_TX_TONE 0x0040
#define SET_POWER   0x0080
#define SET_SQL     0x0100
#define SET_BW      0x0200
#define SET_VFO     0x0400 // vfo=A|B: that VFO, whatever is shown (the UI task's hook, cli_ui_event()), not the screen's
#define SET_RATE    0x0800 // NXDN: rate=48|96 (codeplug_channel_nxdn96()); YSF: rate=dn|vw (codeplug_channel_ysf_vw())

typedef struct {
    uint16_t what; // SET_x
    int vfo;       // with SET_VFO: 0 A, 1 B
    uint32_t rx, tx;
    uint8_t mode, ts, power, sql;
    bool wide;
    uint8_t rate_flag; // with SET_RATE: CODEPLUG_FLAG3_NXDN96 or CODEPLUG_FLAG3_YSF_VW when on, else 0
    uint16_t colour; // the mode's value (cc, nac, ran, can or dgid)
    uint16_t rx_tone, tx_tone;
} cli_set_t;

static cli_set_t pending;
static volatile bool pending_ready; // set by "set", taken by cli_apply_set() in the UI task
static volatile bool pending_taken;
static volatile int dual_pending = -1; // "dual on|off": 1 / 0 for the UI task's hook, -1 none
static volatile bool dual_taken;

// none, 88.5 (CTCSS, Hz), D023N / D023I (DCS, octal digits): as tone_text() writes them
static bool parse_tone(const char *s, uint16_t *value)
{
    if (strcmp(s, "none") == 0) {
        *value = CODEPLUG_CSS_NONE;
        return true;
    }
    if ((s[0] == 'D') && (strlen(s) == 5) && ((s[4] == 'N') || (s[4] == 'I'))) {
        uint16_t code = 0;

        for (int i = 1; i < 4; i++) {
            if ((s[i] < '0') || (s[i] > '7')) {
                return false;
            }
            code = (uint16_t)((code << 4) | (uint16_t)(s[i] - '0'));
        }
        *value = (uint16_t)(TONES_DCS | code | ((s[4] == 'I') ? TONES_DCS_INVERTED : 0));
        return tones_position(*value) != 0; // one of the codes the chip driver can send
    }
    char *end;
    unsigned long whole = strtoul(s, &end, 10);
    unsigned long tenth = 0;

    if (*end == '.') {
        if ((end[1] < '0') || (end[1] > '9') || (end[2] != '\0')) {
            return false;
        }
        tenth = (unsigned long)(end[1] - '0');
    } else if (*end != '\0') {
        return false;
    }
    if ((whole < 60) || (whole > 260)) {
        return false;
    }
    *value = (uint16_t)((whole * 10) + tenth);
    return true;
}

static bool parse_mode(const char *s, uint8_t *mode)
{
    for (uint8_t m = CODEPLUG_MODE_FM; m < CODEPLUG_MODES; m++) {
        if (strcmp(s, codeplug_mode_name(m)) == 0) {
            *mode = m;
            return true;
        }
    }
    return false;
}

// The key of the mode's value (in the channel's colour byte) and its largest value; NULL: the mode has none
static const char *colour_key_of(uint8_t mode, int32_t *max)
{
    switch (mode) {
        case CODEPLUG_MODE_DMR: *max = 15; return "cc";
        case CODEPLUG_MODE_P25: *max = CODEPLUG_P25_NAC_MAX; return "nac";
        case CODEPLUG_MODE_NXDN: *max = CODEPLUG_NXDN_RAN_MAX; return "ran";
        case CODEPLUG_MODE_M17: *max = CODEPLUG_M17_CAN_MAX; return "can";
        case CODEPLUG_MODE_YSF: *max = CODEPLUG_YSF_DGID_MAX; return "dgid";
        default: *max = 0; return NULL;
    }
}

// From SET_KEY_COLOUR on: the modes' own values (one for each mode, colour_key_of())
static const char *const SET_KEYS[] = {"rx",      "tx",   "mode", "ts",  "power", "sql", "bw",  "rx_tone",
                                       "tx_tone", "rate", "cc",   "nac", "ran",   "can", "dgid"};
#define SET_KEY_COLOUR 10 // "cc"

// The words checked whole into s (false: the error written, nothing to set)
static bool parse_set(const cli_args_t *args, uint8_t mode_now, cli_set_t *s, cli_out_t *out)
{
    const char *v;
    int32_t n;

    memset(s, 0, sizeof(*s));
    for (int i = 0; i < args->count; i++) { // every word a known key=value
        const char *eq = strchr(args->word[i], '=');
        bool known = false;

        known = eq && (eq == (args->word[i] + 3)) && (strncmp(args->word[i], "vfo", 3) == 0);
        for (size_t k = 0; eq && (k < (sizeof(SET_KEYS) / sizeof(SET_KEYS[0]))); k++) {
            known |= (strlen(SET_KEYS[k]) == (size_t)(eq - args->word[i])) &&
                     (strncmp(SET_KEYS[k], args->word[i], strlen(SET_KEYS[k])) == 0);
        }
        if (!known) {
            cli_error(out, "%s", args->word[i]);
            return false;
        }
    }
    if ((v = cli_value(args, "rx"))) {
        if (!cli_number(out, v, 0, 0x7FFFFFFF, &n)) {
            return false;
        }
        s->rx = (uint32_t)n;
        s->what |= SET_RX;
    }
    if ((v = cli_value(args, "tx"))) {
        if (!cli_number(out, v, 0, 0x7FFFFFFF, &n)) {
            return false;
        }
        s->tx = (uint32_t)n;
        s->what |= SET_TX;
    }
    if (((s->what & SET_RX) && !codeplug_frequency_is_valid(s->rx)) ||
        ((s->what & SET_TX) && !codeplug_frequency_is_valid(s->tx))) {
        cli_error(out, "%s", (s->what & SET_RX) && !codeplug_frequency_is_valid(s->rx) ? "rx" : "tx");
        return false;
    }
    if ((v = cli_value(args, "mode"))) {
        if (!parse_mode(v, &s->mode)) {
            cli_error(out, "mode=%s", v);
            return false;
        }
        s->what |= SET_MODE;
    }
    if ((v = cli_value(args, "ts"))) {
        if (!cli_number(out, v, 1, 2, &n)) {
            return false;
        }
        s->ts = (uint8_t)n;
        s->what |= SET_TS;
    }
    if ((v = cli_value(args, "power"))) {
        if (!cli_number(out, v, 0, 10, &n)) { // libre_dmr_power: 1 - 10, 0 the master's (the settings')
            return false;
        }
        s->power = (uint8_t)n;
        s->what |= SET_POWER;
    }
    if ((v = cli_value(args, "sql"))) {
        if (!cli_number(out, v, 0, 21, &n)) {
            return false;
        }
        s->sql = (uint8_t)n;
        s->what |= SET_SQL;
    }
    if ((v = cli_value(args, "bw"))) {
        if ((strcmp(v, "12.5") != 0) && (strcmp(v, "25") != 0)) {
            cli_error(out, "bw=%s", v);
            return false;
        }
        s->wide = (strcmp(v, "25") == 0);
        s->what |= SET_BW;
    }
    if ((v = cli_value(args, "rx_tone"))) {
        if (!parse_tone(v, &s->rx_tone)) {
            cli_error(out, "rx_tone=%s", v);
            return false;
        }
        s->what |= SET_RX_TONE;
    }
    if ((v = cli_value(args, "tx_tone"))) {
        if (!parse_tone(v, &s->tx_tone)) {
            cli_error(out, "tx_tone=%s", v);
            return false;
        }
        s->what |= SET_TX_TONE;
    }

    uint8_t mode = (s->what & SET_MODE) ? s->mode : mode_now; // the mode's own value: of the mode it will have
    if ((v = cli_value(args, "rate"))) { // NXDN: NXDN48 / NXDN96; YSF: DN / VW
        bool nxdn = (mode == CODEPLUG_MODE_NXDN) && (!strcmp(v, "48") || !strcmp(v, "96"));
        bool ysf = (mode == CODEPLUG_MODE_YSF) && (!strcmp(v, "dn") || !strcmp(v, "vw"));
        if (!nxdn && !ysf) {
            cli_error(out, "rate=%s", v);
            return false;
        }
        s->rate_flag = !strcmp(v, "96") ? CODEPLUG_FLAG3_NXDN96 : (!strcmp(v, "vw") ? CODEPLUG_FLAG3_YSF_VW : 0);
        s->what |= SET_RATE;
    }
    int32_t max;
    const char *key = colour_key_of(mode, &max);

    for (size_t k = SET_KEY_COLOUR; k < (sizeof(SET_KEYS) / sizeof(SET_KEYS[0])); k++) { // cc nac ran can dgid
        if ((v = cli_value(args, SET_KEYS[k]))) {
            char hex[12];

            if (!key || (strcmp(key, SET_KEYS[k]) != 0)) {
                cli_error(out, "%s", SET_KEYS[k]); // not a value of that mode
                return false;
            }
            snprintf(hex, sizeof(hex), "0x%s", v); // a NAC in hex, as the radio shows it
            if (!cli_number(NULL, (strcmp(key, "nac") == 0) ? hex : v, 0, max, &n)) {
                cli_error(out, "%s=%s", SET_KEYS[k], v);
                return false;
            }
            s->colour = (uint16_t)n;
            s->what |= SET_COLOUR;
        }
    }
    if (s->what == 0) {
        cli_error(out, "args");
        return false;
    }
    return true;
}

// The values of s into c
static void apply_values(codeplug_channel_t *c, const cli_set_t *s)
{
    if (s->what & SET_RX) {
        c->rx_freq = s->rx;
    }
    if (s->what & SET_TX) {
        c->tx_freq = s->tx;
    }
    if (s->what & SET_MODE) {
        c->mode = s->mode;
    }
    if (s->what & SET_TS) {
        c->flag2 = (uint8_t)((c->flag2 & ~0x40) | ((s->ts == 2) ? 0x40 : 0));
    }
    if (s->what & SET_POWER) {
        c->libre_dmr_power = s->power;
    }
    if (s->what & SET_SQL) {
        c->sql = s->sql;
    }
    if (s->what & SET_BW) {
        c->flag4 = (uint8_t)((c->flag4 & ~0x02) | (s->wide ? 0x02 : 0));
    }
    if (s->what & SET_RATE) {
        c->flag3 = (uint8_t)((c->flag3 & ~(CODEPLUG_FLAG3_NXDN96 | CODEPLUG_FLAG3_YSF_VW)) | s->rate_flag);
    }
    if (s->what & SET_RX_TONE) {
        c->rx_tone = s->rx_tone;
    }
    if (s->what & SET_TX_TONE) {
        c->tx_tone = s->tx_tone;
    }
    if (s->what & SET_COLOUR) {
        switch (c->mode) {
            case CODEPLUG_MODE_DMR: c->tx_colour = (uint8_t)s->colour; break;
            case CODEPLUG_MODE_P25: codeplug_set_p25_nac(c, s->colour); break;
            case CODEPLUG_MODE_NXDN: codeplug_set_nxdn_ran(c, (uint8_t)s->colour); break;
            case CODEPLUG_MODE_M17: codeplug_set_m17_can(c, (uint8_t)s->colour); break;
            case CODEPLUG_MODE_YSF: codeplug_set_ysf_dgid(c, (uint8_t)s->colour); break;
            default: break;
        }
    }
}

bool cli_apply_set(codeplug_channel_t *c)
{
    if (!pending_ready || (pending.what & SET_VFO)) { // a VFO named: the hook's (cli_ui_event())
        return false;
    }
    apply_values(c, &pending);
    pending_ready = false;
    pending_taken = true;
    return true;
}

void cli_ui_event(const ui_event_t *ev)
{
    if ((ev->type != UI_EVENT_DATA) || !(ev->what & UI_DATA_CLI_SET)) {
        return;
    }
    if (pending_ready && (pending.what & SET_VFO)) { // that VFO, as the keys change one: written at power off
        apply_values(vfo_screen_vfo(pending.vfo), &pending);
        vfo_screen_mark_changed(pending.vfo);
        dual_watch_paths_changed(); // a path of the dual watch may be that VFO
        pending_ready = false;
        pending_taken = true;
    }
    if (dual_pending >= 0) { // as the quick menu: on, shown over the home screen; off, back to it
        const ui_screen_t *top = ui_top_screen();
        bool on = (dual_pending == 1);

        if (on != dual_watch_is_on()) {
            dual_watch_set(on);
        }
        if (on && ((top == &vfo_screen) || (top == &channel_screen))) {
            (void)dual_watch_show();
        } else if (!on && (top == &dual_watch_screen)) {
            ui_pop();
        }
        dual_pending = -1;
        dual_taken = true;
    }
}

// set [vfo=A|B] KEY=VALUE ...: checked whole, then set in the UI task: by the home screen shown, which tunes to it, or
// (vfo=) by the hook on that VFO whatever is shown
static void run_set(cli_args_t *args, cli_out_t *out)
{
    codeplug_channel_t now;
    cli_set_t s;
    const char *vfo = cli_value(args, "vfo");
    int n = -1;

    if (vfo) {
        n = (strcmp(vfo, "A") == 0) ? 0 : ((strcmp(vfo, "B") == 0) ? 1 : -1);
        if (n < 0) {
            cli_error(out, "vfo=%s", vfo);
            return;
        }
        now = *vfo_screen_vfo(n); // its mode, for the mode's value
    } else if (!radio_get_channel(&now)) {
        cli_error(out, "channel");
        return;
    }
    if (!parse_set(args, now.mode, &s, out)) {
        return;
    }
    if (n >= 0) {
        s.what |= SET_VFO;
        s.vfo = n;
    }
    ui_event_t ev = {.type = UI_EVENT_DATA, .what = UI_DATA_CLI_SET};

    pending = s;
    pending_taken = false;
    pending_ready = true;
    if (!ui_post(&ev)) {
        pending_ready = false;
        cli_error(out, "busy"); // the UI queue full
        return;
    }
    for (int i = 0; (i < 50) && !pending_taken; i++) { // the home screen's turn in the UI task: a few ms
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    if (!pending_taken) {
        pending_ready = false;
        cli_error(out, "screen"); // the channel or VFO screen not shown
        return;
    }
    vTaskDelay(pdMS_TO_TICKS(50)); // tuned after the event
    cli_ok(out);
}

// dual on|off
static void run_dual(cli_args_t *args, cli_out_t *out)
{
    ui_event_t ev = {.type = UI_EVENT_DATA, .what = UI_DATA_CLI_SET};

    if ((args->count != 1) || ((strcmp(args->word[0], "on") != 0) && (strcmp(args->word[0], "off") != 0))) {
        cli_error(out, "args");
        return;
    }
    dual_taken = false;
    dual_pending = (strcmp(args->word[0], "on") == 0) ? 1 : 0;
    if (!ui_post(&ev)) {
        dual_pending = -1;
        cli_error(out, "busy");
        return;
    }
    for (int i = 0; (i < 50) && !dual_taken; i++) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    if (!dual_taken) {
        dual_pending = -1;
        cli_error(out, "busy");
        return;
    }
    vTaskDelay(pdMS_TO_TICKS(50));
    cli_ok(out);
}

const cli_command_t cli_ui_commands[] = {
    // key NAME[+NAME] [press|release|long]: green red up down left right star hash 0-9 sk1 sk2 ptt; sk1+star is star
    // with SK1 held; no kind: pressed and released
    {"key", "", run_key},
    // knob STEPS: the knob turned (+ clockwise)
    {"knob", "", run_knob},
    // ptt on|off: the PTT pressed or released; press|release: held, scanned by the input task (long, repeats)
    {"ptt", "", run_ptt},
    // power off: saved as at power off, then dark (the knob on: the power stays on)
    {"power off", "", run_power_off},
    // sleep: the auto sleep now; a key (or "key" here) wakes the radio
    {"sleep", "", run_sleep},
    // set [vfo=A|B] KEY=VALUE ...: the VFO or the channel shown (vfo=: that VFO, whatever is shown), as the keys would (a VFO saved at power off, a channel's until
    // it is loaded again): rx= tx= (10 Hz) mode=FM|DMR|AM|USB|LSB|P25|NXDN|M17|YSF|D-STAR ts=1|2 power=0-10 (0: the master's) sql=0-21
    // bw=12.5|25 rx_tone= tx_tone=none|88.5|D023N|D023I; the mode's value: cc= (DMR) nac= (P25, hex) ran= (NXDN)
    // can= (M17) dgid= (YSF); NXDN: rate=48|96 (NXDN48 / NXDN96); YSF: rate=dn|vw
    {"set", "", run_set},
    // dual on|off: the dual watch, as the quick menu turns it on or off
    {"dual", "", run_dual},
    // redraw: the screen drawn again (a screenshot)
    {"redraw", "", run_redraw},
    // notice LINE1 [LINE2] [KIND] [SECONDS]: a notice; text ids (text.h), KIND info|tx|ok|error|mail|lock
    {"notice", "", run_notice},
    {NULL, NULL, NULL},
};
