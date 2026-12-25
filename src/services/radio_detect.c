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
 * OpenDMR, frequency detection (radio.h radio_detect_start(), #685): a transmitter nearby found wherever the receiver
 * is, its CTCSS tone or DCS code once the screen has set the receiver on it. As the UV-K5 firmwares' scanner (egzumer
 * app/scanner.c) with the chip's frequency scan (trx.h trx_freq_count()):
 * - hunting: the machine waiting (no squelch, no audio, as the sweep), the receiver set on VHF_PATH and UHF_PATH in
 *   turn (each band its LNA and filters: a VHF transmitter is not counted through the UHF path), a reading on each;
 *   a frequency is taken when three readings of the same path in a row agree within AGREE (no transmitter: the
 *   readings are the noise's, all over the place);
 * - found: the machine runs again on the channel the screen sets on it (radio_detect_read()); on an analog one the
 *   tone scan: a DCS code taken at once, a CTCSS tone when twice the same standard tone; the signal under LOST_DBM for
 *   LOST_MS: hunting again.
 * A digital signal is counted as well when it is on the air all the time (P25, NXDN, a DMR repeater); DMR direct mode
 * (one timeslot: 30 ms on, 30 off) gives no reading (measured 2026-12-23).
 */

#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "trx.h"
#include "tones.h"
#include "radio_internal.h"

#define VHF_PATH     14500000 // 145 MHz (10 Hz units)
#define UHF_PATH     43500000
#define SETTLE_MS    20       // after the receiver moved
#define COUNT_MAX_MS 600      // a reading not done by then: started again
#define AGREE        100      // 1 kHz
#define HITS         3
#define LOST_DBM     (-105)
#define LOST_MS      2000
#define TONE_MS      200      // a tone scan reading
#define POLL_MS      50

typedef enum { IDLE, HUNTING, FOUND } state_t;

static struct {
    volatile bool on;
    volatile uint32_t gen;
} ask;

static state_t state;
static uint32_t gen;
static int path;          // 0: VHF, 1: UHF
static bool counting;
static TickType_t since;  // tuned, or the reading started
static uint32_t last[2];  // each path's last reading
static uint8_t hits[2];
static TickType_t weak_since; // the signal under LOST_DBM since (0: not)
static TickType_t tone_at;
static uint16_t tone_seen; // the last tone scan reading (a standard tone)
static radio_detect_t result;

void radio_detect_start(void)
{
    taskENTER_CRITICAL();
    memset(&result, 0, sizeof(result));
    result.hunting = true;
    result.tone = CODEPLUG_CSS_NONE;
    ask.gen++;
    ask.on = true;
    taskEXIT_CRITICAL();
    radio_wake();
}

void radio_detect_stop(void)
{
    ask.on = false;
    radio_wake();
}

void radio_detect_read(radio_detect_t *out)
{
    taskENTER_CRITICAL();
    *out = result;
    taskEXIT_CRITICAL();
}

// The standard CTCSS tone nearest to a reading (0.1 Hz); CODEPLUG_CSS_NONE: none within 2 Hz
static uint16_t standard_ctcss(uint16_t reading)
{
    uint16_t best = CODEPLUG_CSS_NONE;
    int best_apart = 20;

    for (int i = 1; i < tones_count(); i++) {
        uint16_t tone = tones_at(i);

        if (tone & TONES_DCS) {
            break; // the CTCSS tones come first
        }
        int apart = (int)tone - (int)reading;
        apart = (apart < 0) ? -apart : apart;
        if (apart < best_apart) {
            best_apart = apart;
            best = tone;
        }
    }
    return best;
}

static void tune_path(void)
{
    uint32_t frequency = path ? UHF_PATH : VHF_PATH;

    lna(true, frequency);
    trx_set_frequency(frequency, true); // another band maybe: its settings, not only the synthesiser
    trx_freq_count(false);
    counting = false;
    since = xTaskGetTickCount();
}

static void hunt(void)
{
    state = HUNTING;
    squelch_close(); // no audio while the receiver is elsewhere
    memset(hits, 0, sizeof(hits));
    taskENTER_CRITICAL();
    result.hunting = true;
    taskEXIT_CRITICAL();
    tune_path();
}

// Back on the channel asked for, set up in full (the receiver was on another band, the tone scan on)
static void end(void)
{
    trx_freq_count(false);
    state = IDLE;
    rs.setup_again = true;
    rs.has_new_channel = rs.has_requested;
}

static void found(uint32_t frequency)
{
    trx_freq_count(false);
    taskENTER_CRITICAL();
    result.hunting = false;
    result.frequency = frequency;
    result.tone = CODEPLUG_CSS_NONE;
    result.seq++;
    taskEXIT_CRITICAL();
    state = FOUND;
    weak_since = 0;
    tone_seen = CODEPLUG_CSS_NONE;
    tone_at = xTaskGetTickCount();
    rs.setup_again = true;
    rs.has_new_channel = rs.has_requested; // the channel as it is until the screen sets one on the frequency
}

// Hunting: a reading on each path in turn
static void hunting_step(void)
{
    TickType_t now = xTaskGetTickCount();

    if (!counting) {
        if ((now - since) >= pdMS_TO_TICKS(SETTLE_MS)) {
            trx_freq_count(true);
            counting = true;
            since = now;
        }
        return;
    }
    uint32_t frequency;

    if (!trx_freq_count_read(&frequency)) {
        if ((now - since) >= pdMS_TO_TICKS(COUNT_MAX_MS)) {
            tune_path(); // started again
        }
        return;
    }
    int32_t apart = (int32_t)(frequency - last[path]);

    hits[path] = (((apart < AGREE) && (apart > -AGREE)) ? hits[path] : 0) + 1;
    last[path] = frequency;
    if (hits[path] >= HITS) {
        found(frequency);
        return;
    }
    path ^= 1;
    tune_path();
}

// Found: the tone of an analog channel on it, the signal still there
static void found_step(bool applied)
{
    TickType_t now = xTaskGetTickCount();
    bool on_it = rs.has_channel && (rs.channel.rx_freq == result.frequency);

    if (!on_it) {
        return; // the screen has not set the channel on it yet
    }
    if (applied && is_analog()) {
        trx_css_scan(true);
        tone_seen = CODEPLUG_CSS_NONE;
    }
    if ((now - tone_at) < pdMS_TO_TICKS(TONE_MS)) {
        return;
    }
    tone_at = now;

    uint8_t signal;
    uint8_t noise;

    trx_read_signal(&signal, &noise);
    int dbm = (int)signal - ((result.frequency >= UHF_FROM) ? 167 : 177);
    if (dbm >= LOST_DBM) {
        weak_since = 0;
    } else if (weak_since == 0) {
        weak_since = now;
    } else if ((now - weak_since) >= pdMS_TO_TICKS(LOST_MS)) {
        hunt();
        return;
    }
    if (!is_analog() || (dbm < LOST_DBM)) {
        return;
    }
    uint16_t heard = trx_css_scan_read();

    if ((heard != CODEPLUG_CSS_NONE) && !(heard & TONES_DCS)) {
        heard = standard_ctcss(heard);
    }
    // a DCS code at once (its word checked); a CTCSS tone twice the same
    if ((heard != CODEPLUG_CSS_NONE) && ((heard & TONES_DCS) || (heard == tone_seen))) {
        taskENTER_CRITICAL();
        result.tone = heard;
        taskEXIT_CRITICAL();
    }
    tone_seen = heard;
}

// Each wake of the radio task (radio.c, after a new channel was handed to the machine: applied); true: hunting, the
// machine's pass left out. It runs on a channel that is set up and receiving, not transmitting
bool radio_detect_work(bool applied)
{
    bool can = ask.on && rs.has_channel && !rs.ssbs_running && !rs.ptt_down && !rs.is_transmitting &&
               trx_has_freq_count();

    if (!can) {
        if (state != IDLE) {
            end();
        }
        return false;
    }
    if (rs.has_new_channel) {
        return false; // the screen's channel came after this wake's: the machine sets it up at the next
    }
    if ((state == IDLE) || (gen != ask.gen)) {
        gen = ask.gen;
        path = 0;
        memset(last, 0, sizeof(last));
        hunt();
        return true;
    }
    if (state == HUNTING) {
        if (applied) {
            tune_path(); // the channel set up moved the receiver: this path again
            return true;
        }
        hunting_step();
        return state == HUNTING;
    }
    found_step(applied);
    return state == HUNTING; // lost: hunting again
}

// How long the radio task may sleep while detecting
uint32_t radio_detect_wait_ms(uint32_t otherwise)
{
    return (state == HUNTING) ? POLL_MS : otherwise;
}
