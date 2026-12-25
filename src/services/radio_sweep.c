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
 * OpenDMR, the sweep (radio.h radio_sweep_start(), #576): the receiver steps over a row of frequencies, a short wait
 * on each, and keeps the signal reading of each in bins (a bin the strongest of its points in this pass). It runs in
 * the radio task (radio.c: one point a wake, the state machine waiting meanwhile, so no squelch, no audio, no
 * transmission) on an analog channel the screen set (an FM copy); only the frequency and the LNA change on each point
 * (trx_tune(), as only_retuned()). The scan's sweep also looks for a signal: a point SIGNAL_RISE over the floor (a
 * moving average of the points under it) and not under the threshold stops it there (radio_sweep_found()).
 */

#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "trx.h"
#include "radio_internal.h"

#define SIGNAL_RISE  8 // raw steps (about dB), as the scan's DMR check (scan.c)
#define FLOOR_WEIGHT 8
#define JUMP_POINTS       16 // points: a farther tune is a jump
#define JUMP_SETTLE_TIMES 4  // a jump's wait in settle_ms: the first bin of a pass read as the others

static struct {
    volatile bool on; // asked for (radio_sweep_start(), radio_sweep_stop())
    volatile uint32_t gen;
    radio_sweep_t s;
    uint32_t from;
} ask;

static bool running;     // the receiver is being stepped (radio task)
static uint32_t gen;     // the request running
static uint32_t at;      // the point tuned now
static TickType_t tuned; // when
static TickType_t settle; // its wait (tune())
static int16_t last_bin;
static uint16_t floor_q4; // the floor, 16ths of a raw step; 0: none yet
static uint8_t bins[RADIO_SWEEP_MAX];
static uint32_t peaks[RADIO_SWEEP_MAX]; // the point of each bin's reading (its strongest)
static volatile uint32_t passes;
static volatile bool found;
static volatile uint32_t found_frequency;
static volatile uint32_t position; // the frequency tuned now (radio_sweep_position())

static bool same_row(const radio_sweep_t *a, const radio_sweep_t *b)
{
    return (a->first == b->first) && (a->step == b->step) && (a->count == b->count) && (a->bins == b->bins);
}

bool radio_sweep_start(const radio_sweep_t *sweep, uint32_t from)
{
    if ((sweep->count < 2) || (sweep->bins < 2) || (sweep->bins > RADIO_SWEEP_MAX) || (sweep->step == 0) ||
        (sweep->settle_ms == 0)) {
        return false;
    }
    taskENTER_CRITICAL();
    if (!same_row(sweep, &ask.s)) { // another row: its readings from nothing
        memset(bins, 0, sizeof(bins));
        memset(peaks, 0, sizeof(peaks));
        passes = 0;
        floor_q4 = 0;
    }
    ask.s = *sweep;
    ask.from = (from < sweep->count) ? from : 0;
    ask.gen++;
    ask.on = true;
    found = false;
    taskEXIT_CRITICAL();
    radio_wake();
    return true;
}

void radio_sweep_stop(void)
{
    ask.on = false;
    found = false;
    radio_wake();
}

uint32_t radio_sweep_read(uint8_t *out, uint16_t count)
{
    uint32_t n;

    if (count > RADIO_SWEEP_MAX) {
        count = RADIO_SWEEP_MAX;
    }
    taskENTER_CRITICAL();
    memcpy(out, bins, count);
    n = passes;
    taskEXIT_CRITICAL();
    return n;
}

bool radio_sweep_found(uint32_t *frequency)
{
    bool was;

    taskENTER_CRITICAL();
    was = found;
    found = false;
    if (was && (frequency != NULL)) {
        *frequency = found_frequency;
    }
    taskEXIT_CRITICAL();
    return was;
}

uint32_t radio_sweep_position(void)
{
    return position;
}

static uint32_t point(uint32_t i)
{
    if (ask.s.step == RADIO_STEP_8K33) {
        return radio_8k33_frequency(radio_8k33_number(ask.s.first) + i);
    }
    return ask.s.first + (i * ask.s.step);
}

uint32_t radio_sweep_peak(uint16_t bin)
{
    uint32_t frequency = 0;

    taskENTER_CRITICAL();
    if ((bin < ask.s.bins) && (bins[bin] != 0)) {
        frequency = point(peaks[bin]);
    }
    taskEXIT_CRITICAL();
    return frequency;
}

static void tune(uint32_t i)
{
    uint32_t frequency = point(i);
    uint32_t jump = (i > at) ? (i - at) : (at - i);

    // A jump (back to the start of the row, a new start): the synthesiser a longer way, more time to lock
    settle = pdMS_TO_TICKS(ask.s.settle_ms * ((jump > JUMP_POINTS) ? JUMP_SETTLE_TIMES : 1U));
    at = i;
    position = frequency;
    lna(true, frequency);
    trx_tune(frequency);
    tuned = xTaskGetTickCount();
}

// The receiver back on the channel's frequency, as only_retuned() leaves it
static void end(void)
{
    running = false;
    if (rs.has_channel) {
        lna(true, rs.channel.rx_freq);
        trx_tune(rs.channel.rx_freq);
    }
}

// A signal at point i: over the floor, and not under the threshold (dBm, by the band's scale: radio_signal())
static bool candidate(uint8_t signal, uint32_t frequency)
{
    int threshold = ask.s.threshold_dbm;

    if (floor_q4 == 0) {
        floor_q4 = (uint16_t)(signal * 16);
        return false;
    }
    if ((threshold != 0) && (((int)signal - ((radio_band_of(frequency) == 2) ? 167 : 177)) < threshold)) {
        return false;
    }
    return (signal * 16) >= (floor_q4 + (SIGNAL_RISE * 16));
}

static uint32_t next(uint32_t i)
{
    if (ask.s.direction < 0) {
        return (i == 0) ? (ask.s.count - 1) : (i - 1);
    }
    return ((i + 1) >= ask.s.count) ? 0 : (i + 1);
}

// Each wake of the radio task, after a new channel was handed to the machine (applied: it moved the receiver, the
// point is tuned again); true: sweeping, the machine's pass left out. It runs only on an analog channel that is set up
// and receiving: a channel still to apply, the PTT or a transmission end it (the machine then does its work), and it
// goes on after them.
bool radio_sweep_work(bool applied)
{
    bool can = ask.on && rs.has_channel && is_analog() && !rs.ssbs_running && !rs.has_new_channel &&
               !rs.ptt_down && !rs.is_transmitting;

    if (!can) {
        if (running) {
            end();
        }
        return false;
    }
    if (!running || applied || (gen != ask.gen)) {
        bool same = running && (gen == ask.gen);

        running = true;
        gen = ask.gen;
        last_bin = -1;
        squelch_close(); // no audio while the receiver steps
        tune(same ? at : ask.from);
        return true;
    }
    if ((xTaskGetTickCount() - tuned) < settle) {
        return true; // woken early (radio_wake())
    }

    uint8_t signal;
    uint8_t noise;
    uint32_t frequency = point(at);
    int bin = (int)(((uint64_t)at * ask.s.bins) / ask.s.count);
    uint32_t after = next(at);

    trx_read_signal(&signal, &noise);
    taskENTER_CRITICAL();
    if ((bin != last_bin) || (signal > bins[bin])) { // a bin of many points: the strongest of this pass
        bins[bin] = signal;
        peaks[bin] = at;
    }
    if (((ask.s.direction < 0) ? after > at : after < at)) {
        passes++;
    }
    taskEXIT_CRITICAL();
    last_bin = (int16_t)bin;

    if (ask.s.trigger && candidate(signal, frequency)) {
        found_frequency = frequency;
        found = true;
        ask.on = false; // it stays tuned there: the screen sets the channel to check it
        running = false;
        return false;
    }
    if (ask.s.trigger) {
        floor_q4 = (uint16_t)((((uint32_t)floor_q4 * (FLOOR_WEIGHT - 1)) + (signal * 16U) + (FLOOR_WEIGHT / 2)) /
                              FLOOR_WEIGHT);
    }
    tune(after);
    return true;
}

// How long the radio task may sleep: until the point tuned has settled
uint32_t radio_sweep_wait_ms(uint32_t otherwise)
{
    if (!running) {
        return otherwise;
    }
    TickType_t gone = xTaskGetTickCount() - tuned;
    TickType_t settle = pdMS_TO_TICKS(ask.s.settle_ms);

    return (gone >= settle) ? 1 : (uint32_t)(settle - gone);
}
