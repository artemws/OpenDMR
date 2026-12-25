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
 * OpenDMR, screen: transmit (uiTxScreen.c and ui/widgets/txPanel.c of the main firmware, DM-32 drawing;
 * docs/ui-design.md 5.4). The screen is drawn first, then the radio transmits; the timer is drawn each second. The PTT
 * release, or the channel's timeout, ends it. A DTMF sequence (tx_screen_send_dtmf()) ends by itself.
 */

#include <stdio.h>
#include <string.h>
#include "widgets.h"
#include "draw.h"
#include "fonts.h"
#include "framebuffer.h"
#include "systime.h"
#include "settings.h"
#include "icons.h"
#include "radio.h"
#include "list_screen.h"
#include "sound.h"
#include "dmr.h"
#include "tx_target.h"
#include "tx_screen.h"
#include "aprs.h"
#include "lock_screen.h"
#include "extra_options.h"

// The card style (widgets.h), as the caller's card (qso_panel.c) but for the transmission: the label on the header
// line, a card with the transmit colour's edge (the title large, the frequency under it), a chip under it (the TG or
// contact, or the NAC / RAN / CAN / DG-ID), then the timer and its bar
#define CARD_Y        60
#define CARD_H        80
#define IN_X          (WIDGET_SAFE + 10) // text on a plain card (colour edges: the frequency cards only)
#define IN_RIGHT      (FB_WIDTH - WIDGET_SAFE - 8)
#define TITLE_TOP     4  // the title's room in the card, from its top
#define TITLE_H       40
#define FREQ_BASELINE 72 // the frequency's baseline in the card
#define CHIPS_GAP     8  // under the card
#define TIMER_Y       180
#define TIMER_BAR_Y   240
#define TIMER_BAR_H   8
#define POSITION_Y    250 // the own GPS position (Display options), under the timer bar
// The refused page, no cards: the reason large in the warning (or transmit) colour, the hint under it, a separator,
// then what was to be transmitted (the title, the frequency)
#define REFUSED_RIGHT      (FB_WIDTH - WIDGET_SAFE)
#define REASON_Y           60
#define HINT_Y             104
#define REFUSED_LINE_Y     138
#define WHAT_Y             148
#define WHAT_FREQ_BASELINE 60 // from WHAT_Y
#define WARNING_S          10 // the last seconds before the timeout: in the warning colour
#define TOT_UNIT_S    15 // codeplug tot: 15 s units, 0: none
#define TOT_BEEP_S    5  // the timeout warning (Timeout beep on): a beep each second of the last TOT_BEEP_S s

#define FLAG4_WIDE 0x02
#define TONE_BURST_HZ 1750
#define BEEP_DMR_TX_START 0x01 // settings.beep_options
#define BEEP_POLL_MS      10
#define LATCH_END_MS      3000 // latched: the timeout / no repeater page closes by itself after this

typedef enum {
    TX_REFUSED,
    TX_STARTING, // drawn, not transmitting yet
    TX_BEEPING,  // DMR: the start beep plays, then it transmits (uiTxScreen.c, as the stock firmware)
    TX_ON,
    TX_TIMEOUT,
    TX_NO_REPEATER,
} tx_state_t;

static struct {
    char label[48];
    char title[48];
    tx_target_t target; // DMR: the TG / PC and the timeslot of this transmission
    codeplug_channel_t channel;
    tx_state_t state;
    radio_tx_check_t refused;
    uint32_t start_ms;
    bool latched; // PTT latch: the PTT was released while transmitting; a press (or RED) ends it
} tx;

static const ui_screen_t tx_screen;
static uint8_t signal_key = UI_KEY_COUNT; // the key sending 1750 Hz or DTMF; UI_KEY_COUNT: none

// A DTMF sequence being sent (dtmfProcess()): length 0 when none
static struct {
    uint8_t code[CODEPLUG_DTMF_CODE_LENGTH];
    uint8_t length;
    uint8_t position;
    bool in_tone;
    codeplug_dtmf_durations_t durations;
} sequence;

#define DTMF_STAR 14
#define DTMF_HASH 15

void tx_screen_open_to(const char *label, const char *title, const codeplug_channel_t *channel,
                       const tx_target_t *target)
{
    ui_tune(); // the channel of the screen the PTT was pressed on, now: enter() checks it, then it transmits on it
    snprintf(tx.label, sizeof(tx.label), "%s", label ? label : "");
    snprintf(tx.title, sizeof(tx.title), "%s", title ? title : "");
    memcpy(&tx.channel, channel, sizeof(tx.channel));
    if (target) {
        memcpy(&tx.target, target, sizeof(tx.target));
    } else {
        tx_target_get(&tx.channel, &tx.target); // from the screen the PTT was pressed on
    }
    ui_push(&tx_screen, (void *)&tx);
}

void tx_screen_open(const char *label, const char *title, const codeplug_channel_t *channel)
{
    tx_screen_open_to(label, title, channel, NULL);
}

static uint32_t elapsed_s(void)
{
    return (systime_get_ms() - tx.start_ms) / 1000;
}

// The DTMF pair of a code 0 - 15 ("0123456789ABCD*#")
static void dtmf_pair(uint8_t code, uint16_t *low, uint16_t *high)
{
    static const uint16_t rows[4] = {697, 770, 852, 941};
    static const uint16_t columns[4] = {1209, 1336, 1477, 1633};
    static const uint8_t places[16] = {13, 0, 1, 2, 4, 5, 6, 8, 9, 10, 3, 7, 11, 15, 12, 14}; // row * 4 + column

    *low = rows[places[code & 0x0F] / 4];
    *high = columns[places[code & 0x0F] % 4];
}

bool tx_screen_send_dtmf(const uint8_t *code)
{
    codeplug_channel_t channel;
    char shown[CODEPLUG_DTMF_CODE_LENGTH + 1];
    uint8_t length = 0;

    if (lock_screen_refuses_tx()) {
        return false; // before the sequence is set: the next PTT would send it
    }
    if (!radio_get_channel(&channel) || (channel.mode == CODEPLUG_MODE_DMR)) {
        return false;
    }
    while ((length < CODEPLUG_DTMF_CODE_LENGTH) && (code[length] != 0xFF)) {
        shown[length] = "0123456789ABCD*#"[code[length] & 0x0F];
        length++;
    }
    if (length == 0) {
        return false;
    }
    shown[length] = '\0';
    memcpy(sequence.code, code, length);
    sequence.length = length;
    sequence.position = 0;
    sequence.in_tone = false;
    codeplug_get_dtmf_durations(&sequence.durations);
    tx_screen_open("DTMF", shown, &channel);
    return true;
}

// dtmfGetToneDuration() / dtmfProcess(): a tone and a pause of half the digit time each; the first digit longer by
// the first digit time, * and # by their own (x 10 ms, as the main firmware); the tail after the last one. The time to
// the next step, 0: done.
static uint32_t sequence_step(void)
{
    uint32_t half = 1000 / (sequence.durations.rate * 2);

    if (sequence.in_tone) {
        radio_tx_signal(0, 0);
        sound_play_dtmf(0, 0); // silence, the speaker kept on for the next digit
        sequence.in_tone = false;
        sequence.position++;
        return (sequence.position < sequence.length) ? half : (half + (sequence.durations.tail * 100U));
    }
    if (sequence.position >= sequence.length) {
        sound_play(NULL);
        return 0;
    }

    uint8_t code = sequence.code[sequence.position];
    uint32_t extra = 0;
    uint16_t low;
    uint16_t high;

    if ((code == DTMF_STAR) || (code == DTMF_HASH)) {
        extra = sequence.durations.other_duration * 10U;
    } else if (sequence.position == 0) {
        extra = sequence.durations.first_duration * 10U;
    }
    dtmf_pair(code, &low, &high);
    radio_tx_signal(low, high);
    sound_play_dtmf(low, high);
    sequence.in_tone = true;
    return half + extra;
}

static void stop(void)
{
    if ((tx.state == TX_STARTING) || (tx.state == TX_BEEPING) || (tx.state == TX_ON)) {
        radio_transmit(false);
    }
}

static void enter(void *arg)
{
    if (!arg) {
        return; // nothing goes over it
    }
    tx.refused = radio_tx_check();
    tx.latched = false;
    tx.state = (tx.refused == RADIO_TX_OK) ? TX_STARTING : TX_REFUSED;
    if (tx.state == TX_STARTING) {
        ui_timer_start(0); // after the first draw: start()
    } else {
        sound_play(SOUND_ERROR); // menuTxScreenHandleTxTermination()
    }
}

static bool dmr(void)
{
    return (tx.channel.mode == CODEPLUG_MODE_DMR);
}

// The first event after the push: the screen is on the display, now transmit (DMR direct mode and the other digital
// modes: after the start beep / talk permit tone;
// repeater mode: the beep once the repeater answers, before the voice, as the stock firmware's TX permit tone: #579)
static void start(void)
{
    // the user's talk permit tone in any digital mode (#364), else the DMR start beep
    const int16_t *melody = (tx.state != TX_STARTING) ? NULL
                          : sound_tx_start(dmr() && (settings.beep_options & BEEP_DMR_TX_START),
                                           codeplug_mode_is_digital(tx.channel.mode) && !sequence.length);
    bool beep = (melody != NULL);
    bool repeater = dmr() && dmr_repeater_mode();

    dmr_repeater_answer_beep(beep && repeater);
    if (beep && !repeater) {
        sound_play(melody);
        tx.state = TX_BEEPING;
        ui_timer_start(BEEP_POLL_MS);
        return;
    }
    if (sequence.length) {
        radio_transmit_plain(); // the DTMF alone, as the main firmware
    } else {
        radio_transmit(true);
    }
    tx.start_ms = systime_get_ms();
    tx.state = TX_ON;
    // a sequence: the first digit delay (x 100 ms) first, the preamble
    ui_timer_start(sequence.length ? (sequence.durations.first_digit_delay * 100U) : 1000);
}

// The DTMF pair of a keypad key (low, high); false: not a DTMF key
static bool dtmf_of(uint8_t key, uint16_t *low, uint16_t *high)
{
    int digit = ui_key_digit(key);

    if (digit >= 0) {
        dtmf_pair((uint8_t)digit, low, high);
    } else if (key == UI_KEY_STAR) {
        dtmf_pair(DTMF_STAR, low, high);
    } else if (key == UI_KEY_HASH) {
        dtmf_pair(DTMF_HASH, low, high);
    } else {
        return false;
    }
    return true;
}

// uiTxScreen.c: while transmitting FM, SK2 held sends 1750 Hz, a keypad key held its DTMF, heard here too; the key
// gets no key beep. true: the key was one of them.
static bool signal_keys(const ui_event_t *ev)
{
    uint16_t low;
    uint16_t high;

    if ((ev->type == UI_EVENT_KEY_PRESS) && (signal_key == UI_KEY_COUNT) && (tx.state == TX_ON) &&
        (tx.channel.mode != CODEPLUG_MODE_DMR)) {
        if (ev->key == UI_KEY_SK2) {
            radio_tx_signal(TONE_BURST_HZ, 0);
            sound_play(SOUND_1750);
        } else if (dtmf_of(ev->key, &low, &high)) {
            radio_tx_signal(low, high);
            sound_play_dtmf(low, high);
        } else {
            return false;
        }
        signal_key = ev->key;
        return true;
    }
    if ((ev->key == signal_key) && ((ev->type == UI_EVENT_KEY_RELEASE) || (ev->type == UI_EVENT_KEY_LONG))) {
        if (ev->type == UI_EVENT_KEY_RELEASE) {
            radio_tx_signal(0, 0);
            sound_play(NULL);
            signal_key = UI_KEY_COUNT;
        }
        ui_key_beep(NULL);
        return true;
    }
    return false;
}

// While a DTMF sequence is sent: the timer steps it, RED stops it, the end closes the screen
static bool handle_sequence(const ui_event_t *ev)
{
    uint32_t next;

    if (ev->type == UI_EVENT_TIMER) {
        if (tx.state == TX_STARTING) {
            start();
            return true;
        }
        next = (tx.state == TX_ON) ? sequence_step() : 0;
        if (next != 0) {
            ui_timer_start(next);
            return sequence.in_tone; // the timer drawn at each digit
        }
    } else if ((ev->type != UI_EVENT_KEY_PRESS) || (ev->key != UI_KEY_RED)) {
        return false; // no other key while sending; refused: RED goes back
    }
    ui_timer_stop();
    ui_pop(); // leave() ends it
    return false;
}

// PTT latch (Radio options): only with a channel TOT (as OpenGD77: never an endless transmission), not for the VOX
// nor a DTMF sequence
static bool latch_allowed(const ui_event_t *ev)
{
    return (settings.bitfield_options & SETTINGS_BIT_PTT_LATCH) && (tx.channel.tot != 0) &&
           (ev->what != UI_KEY_FROM_VOX) &&
           ((tx.state == TX_STARTING) || (tx.state == TX_BEEPING) || (tx.state == TX_ON));
}

static void end_signal(void)
{
    if (signal_key != UI_KEY_COUNT) {
        radio_tx_signal(0, 0);
        sound_play(NULL);
        signal_key = UI_KEY_COUNT;
    }
}

static bool handle(const ui_event_t *ev)
{
    bool ptt_up = (ev->type == UI_EVENT_KEY_RELEASE) && (ev->key == UI_KEY_PTT);
    bool end = ptt_up;
    uint32_t tot = tx.channel.tot * TOT_UNIT_S;

    if (sequence.length) {
        return handle_sequence(ev);
    }
    if (tx.latched) {
        // the PTT is up: its press ends the transmission (its release then goes to the screen under this one), RED
        // too; the timer closes the timeout page
        end = (ev->type == UI_EVENT_KEY_PRESS) && ((ev->key == UI_KEY_PTT) || (ev->key == UI_KEY_RED));
        if ((ev->type == UI_EVENT_TIMER) && ((tx.state == TX_TIMEOUT) || (tx.state == TX_NO_REPEATER))) {
            end = true;
        }
        if (ptt_up) {
            return false;
        }
    } else if (ptt_up && latch_allowed(ev)) {
        end_signal(); // a 1750 Hz / DTMF key held with it
        tx.latched = true;
        return true;
    }
    if (!end && signal_keys(ev)) {
        return false;
    }
    if (end) {
        end_signal();
        if ((tx.state == TX_ON) && !dmr()) {
            aprs_after_ptt(); // the PTT mode's beacon
        }
        if (tx.latched && (ev->key == UI_KEY_RED)) {
            ui_key_beep(NULL);
        }
        stop();
        ui_timer_stop();
        ui_pop();
        return false;
    }

    switch (tx.state) {
        case TX_STARTING:
            if (ev->type == UI_EVENT_TIMER) {
                start();
                return true;
            }
            break;
        case TX_BEEPING:
            if (ev->type == UI_EVENT_TIMER) {
                if (sound_is_playing()) {
                    ui_timer_start(BEEP_POLL_MS);
                } else {
                    start();
                }
                return true;
            }
            break;
        case TX_ON:
            if (ev->type == UI_EVENT_TIMER) {
                if (dmr() && dmr_repeater_failed()) {
                    stop();
                    tx.state = TX_NO_REPEATER;
                    sound_play(SOUND_ERROR);
                    if (tx.latched) {
                        ui_timer_start(LATCH_END_MS); // no PTT to release
                    }
                    return true;
                }
                if ((tot > 0) && (elapsed_s() >= tot)) {
                    stop();
                    tx.state = TX_TIMEOUT;
                    sound_play(SOUND_TX_TIMEOUT);
                    if (tx.latched) {
                        ui_timer_start(LATCH_END_MS);
                    }
                    return true;
                }
                if ((tot > 0) && (settings.tx_timeout_beep_x5_secs > 0)) {
                    uint32_t remain = tot - elapsed_s();

                    /* the last TOT_BEEP_S seconds: one beep a second (several in a row) */
                    if ((remain >= 1) && (remain <= TOT_BEEP_S)) {
                        sound_play(SOUND_TOT_WARN);
                    }
                }
                ui_timer_start(1000 - ((systime_get_ms() - tx.start_ms) % 1000));
                return true;
            }
            break;
        default:
            break;
    }
    return false; // no other key while transmitting; the refused and timeout pages wait for the PTT release
}

static void leave(void)
{
    if (signal_key != UI_KEY_COUNT) {
        radio_tx_signal(0, 0);
        sound_play(NULL);
        signal_key = UI_KEY_COUNT;
    }
    if (sequence.length) {
        radio_tx_signal(0, 0);
        sound_play(NULL);
        sequence.in_tone = false;
    }
    sequence.length = 0;
    stop();
    tx.state = TX_REFUSED;
}

static void draw_bottom(void)
{
    bars_mode_t bottom = {0};
    int power = (tx.channel.libre_dmr_power != 0) ? (tx.channel.libre_dmr_power - 1) : settings.tx_power_level;

    bottom.mode = codeplug_mode_name(tx.channel.mode);
    bottom.item1 = bars_power_label(power);
    bottom.item2 = (tx.channel.mode == CODEPLUG_MODE_NXDN) ? (codeplug_channel_nxdn96(&tx.channel) ? "12.5K" : "6.25K")
                                                           : ((tx.channel.flag4 & FLAG4_WIDE) ? "25K" : "12.5K");
    bars_draw_mode(&bottom);
}

// The title (or the reason) in a line's room from x to right: 32 px bold, 24 px when it doesn't fit, else cut
static void draw_title(int32_t x, int32_t right, int32_t y, const char *title, theme_colour_t colour)
{
    static const font_t *const fonts[] = {&font_roboto32_bold, &font_roboto24_bold};

    layout_text(title, fonts, 2, x, y, right - x, TITLE_H, colour);
}

// The transmit frequency in the channel screen's style from x, "MHz" on its baseline right aligned at right
static void draw_frequency(int32_t x, int32_t right, int32_t baseline, theme_colour_t colour)
{
    const freq_style_t *style = &FREQ_STYLE_CHANNEL;
    char buffer[16];

    digit_entry_format_frequency(tx.channel.tx_freq, buffer, sizeof(buffer));
    (void)freq_text_draw(x, baseline - style->large->ascent, buffer, style, colour);
    draw_text(right, baseline - FREQ_UNIT_FONT->ascent, "MHz", FREQ_UNIT_FONT, FONT_ALIGN_RIGHT,
              THEME_COLOUR_TEXT_DIM);
}

// "Can't transmit" / "TX timeout" (uiTxScreen.c drawTxRefused()): the status bar and the reason in the warning colour
// for a timeout, else in the transmit colour
static void draw_refused(void)
{
    bool timeout = (tx.state == TX_TIMEOUT);
    theme_colour_t colour = timeout ? THEME_COLOUR_WARNING : THEME_COLOUR_TX;
    bars_status_t bar = {.state = timeout ? BARS_WARNING : BARS_TRANSMITTING};
    const char *hint = NULL;
    char big[40];

    if (tx.state == TX_NO_REPEATER) {
        snprintf(big, sizeof(big), "%s", text(TEXT_UI_NO_REPEATER));
        hint = tx.latched ? NULL : text(TEXT_UI_RELEASE_PTT); // latched: it closes by itself
    } else if (timeout) {
        uint32_t tot = tx.channel.tot * TOT_UNIT_S;

        snprintf(big, sizeof(big), "%lu:%02lu", (unsigned long)(tot / 60), (unsigned long)(tot % 60));
        hint = tx.latched ? NULL : text(TEXT_UI_RELEASE_PTT); // latched: it closes by itself
    } else if (tx.refused == RADIO_TX_RF_NO_LOCK) {
        snprintf(big, sizeof(big), "%s", text(TEXT_RF_NO_LOCK));
        hint = text(TEXT_UI_RF_NO_LOCK_HINT);
    } else if (tx.refused == RADIO_TX_RX_ONLY) {
        snprintf(big, sizeof(big), "%s", text(TEXT_RX_ONLY));
        hint = text(TEXT_UI_RX_ONLY_HINT);
    } else if (tx.refused == RADIO_TX_RX_MODE) {
        snprintf(big, sizeof(big), "%s %s", codeplug_mode_name(tx.channel.mode), text(TEXT_RX_ONLY));
        hint = text(TEXT_UI_RX_MODE_HINT);
    } else if (tx.refused == RADIO_TX_NO_CALLSIGN) {
        snprintf(big, sizeof(big), "%s", text(TEXT_NO_CALLSIGN));
        hint = text(TEXT_UI_NO_CALLSIGN_HINT);
    } else if (tx.refused == RADIO_TX_NO_FWDATA) {
        snprintf(big, sizeof(big), "%s", text(TEXT_NO_FWDATA));
        hint = text(TEXT_UI_NO_FWDATA_HINT);
    } else {
        snprintf(big, sizeof(big), "%s", text(TEXT_OUT_OF_BAND));
        hint = text(TEXT_UI_OUT_OF_BAND_HINT);
    }

    bars_draw_status(&bar);
    header_line_draw(HEADER_LINE_Y, text(timeout ? TEXT_UI_TX_TIMEOUT : TEXT_UI_TX_REFUSED), NULL);

    // The reason large in its colour, the hint under it
    draw_title(WIDGET_SAFE, REFUSED_RIGHT, REASON_Y, big, colour);
    if (hint) {
        draw_text_fitted(WIDGET_SAFE, HINT_Y, hint, &font_roboto17, REFUSED_RIGHT - WIDGET_SAFE,
                         THEME_COLOUR_TEXT_LABEL);
    }
    separator_draw(WIDGET_SAFE, REFUSED_LINE_Y, REFUSED_RIGHT - WIDGET_SAFE);

    // What was to be transmitted: the title, the frequency
    draw_text_fitted(WIDGET_SAFE, WHAT_Y, tx.title, &font_roboto22, REFUSED_RIGHT - WIDGET_SAFE, THEME_COLOUR_TEXT);
    draw_frequency(WIDGET_SAFE, REFUSED_RIGHT, WHAT_Y + WHAT_FREQ_BASELINE, THEME_COLOUR_TEXT_SECOND);
    draw_bottom();
}

// The time left of the timeout (with its bar), or the time elapsed without one: the time large on the left, what it
// is on the right on its baseline
static void draw_timer(void)
{
    uint32_t tot = tx.channel.tot * TOT_UNIT_S;
    int32_t since = (int32_t)(ui_frame_ms() - tx.start_ms); // the frame's time: the same second in each window
    uint32_t elapsed = ((tx.state == TX_ON) && (since > 0)) ? ((uint32_t)since / 1000) : 0;
    uint32_t seconds = (tot > 0) ? ((elapsed < tot) ? (tot - elapsed) : 0) : elapsed;
    bool warning = (tot > 0) && (seconds <= WARNING_S);
    int32_t label_y = TIMER_Y + font_roboto44_bold.ascent - font_roboto17.ascent;
    char buffer[32];

    snprintf(buffer, sizeof(buffer), "%lu:%02lu", (unsigned long)(seconds / 60), (unsigned long)(seconds % 60));
    draw_text(WIDGET_SAFE, TIMER_Y, buffer, &font_roboto44_bold, FONT_ALIGN_LEFT,
              warning ? THEME_COLOUR_WARNING : THEME_COLOUR_TEXT);
    if (tot > 0) {
        snprintf(buffer, sizeof(buffer), "%s %lu:%02lu", text(TEXT_UI_TIME_LEFT_OF), (unsigned long)(tot / 60),
                 (unsigned long)(tot % 60));
        draw_text(FB_WIDTH - WIDGET_SAFE, label_y, buffer, &font_roboto17, FONT_ALIGN_RIGHT, THEME_COLOUR_TEXT_LABEL);
        level_bar_draw(WIDGET_SAFE, TIMER_BAR_Y, FB_WIDTH - (2 * WIDGET_SAFE), TIMER_BAR_H,
                       (int)((seconds * 100) / tot), warning ? THEME_COLOUR_WARNING : THEME_COLOUR_TX);
    } else {
        draw_text(FB_WIDTH - WIDGET_SAFE, label_y, text(TEXT_UI_ELAPSED), &font_roboto17, FONT_ALIGN_RIGHT,
                  THEME_COLOUR_TEXT_LABEL);
    }
}

// A chip under the card, when it fits (a long contact name)
static void chip_add(icons_id_t icon, const char *chip_text, theme_colour_t colour, bool strong)
{
    const font_t *font = &font_roboto17;

    if (chip_text[0] && ((WIDGET_SAFE + chip_width(icon, chip_text, font)) <= (FB_WIDTH - WIDGET_SAFE))) {
        (void)chip_draw_icon(WIDGET_SAFE, CARD_Y + CARD_H + CHIPS_GAP, icon, chip_text, font, colour, strong);
    }
}

static void draw(void)
{
    bars_status_t bar = {.state = BARS_TRANSMITTING}; // the bar red; FM has no items
    char ts[8];
    char cc[12];

    if ((tx.state == TX_REFUSED) || (tx.state == TX_TIMEOUT) || (tx.state == TX_NO_REPEATER)) {
        draw_refused();
        return;
    }

    if (dmr()) { // the timeslot and colour code on the status bar (docs/ui-design.md 5.4)
        snprintf(ts, sizeof(ts), "TS%d", tx.target.timeslot);
        snprintf(cc, sizeof(cc), "CC%d", codeplug_colour_code(&tx.channel));
        bar.item1 = ts;
        bar.item1_bold = true;
        bar.item2 = cc;
    }
    bars_draw_status(&bar);
    header_line_draw(HEADER_LINE_Y, tx.label, NULL);

    // The transmission's card: the title large, the frequency under it
    card_draw(CARD_Y, CARD_Y + CARD_H, CARD_RADIUS, false, 0);
    draw_title(IN_X, IN_RIGHT, CARD_Y + TITLE_TOP, tx.title, THEME_COLOUR_TEXT);
    draw_frequency(IN_X, IN_RIGHT, CARD_Y + FREQ_BASELINE, THEME_COLOUR_TEXT_SECOND);

    // The chip under it: DMR where it goes (the TG or contact); the NAC, RAN, CAN or DG-ID of the other digital modes
    if (dmr()) {
        bool pc = ((tx.target.id >> 24) == TX_TARGET_PC_FLAG);

        chip_add((pc ? ICONS_CONTACT : ICONS_TALKGROUP), tx.target.name, THEME_COLOUR_TX, true);
    } else {
        cc[0] = '\0';
        if (tx.channel.mode == CODEPLUG_MODE_P25) {
            snprintf(cc, sizeof(cc), "NAC %03X", codeplug_p25_nac(&tx.channel));
        } else if (tx.channel.mode == CODEPLUG_MODE_NXDN) {
            snprintf(cc, sizeof(cc), "RAN %u", (unsigned)codeplug_nxdn_ran(&tx.channel));
        } else if (tx.channel.mode == CODEPLUG_MODE_M17) {
            snprintf(cc, sizeof(cc), "CAN %u", (unsigned)codeplug_m17_can(&tx.channel));
        } else if (tx.channel.mode == CODEPLUG_MODE_YSF) {
            snprintf(cc, sizeof(cc), "DG-ID %u", (unsigned)codeplug_ysf_dgid(&tx.channel));
        }
        chip_add(ICONS_COUNT, cc, THEME_COLOUR_TEXT_DIM, false);
    }
    draw_timer();
    if (extra_option(EXTRA_OPTION_OWN_POSITION)) {
        own_position_draw(POSITION_Y, OWN_POSITION_ROW_H, &font_roboto20); // the own GPS position, to read it out (#681)
    }
    draw_bottom();
}

static const ui_screen_t tx_screen = {
    .enter = enter,
    .leave = leave,
    .handle = handle,
    .draw = draw,
};
