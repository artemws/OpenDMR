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
 * OpenDMR, service: the software receivers' common running (afrx.h).
 *
 * The task looks at the recording every 1 ms: the samples the tick took since (p25_phy.c, at the receiver's rate) go to
 * the receiver. The PTT held (and the receiver's tx_ready()): the
 * receiver's call ended, the playback and the recording off, its transmit() (which returns once the PTT is released
 * and its transmission is out, or, DMR in repeater mode, once the repeater's wake-up is sent), then the recording,
 * the receiver's state and the playback again.
 *
 * The samples' time (afrx_sample_us()): the input samples' (38.4 kHz) count at a half's end against the time it was
 * seen, the earliest of the last CLOCK_EDGES (each a little late), the receiver's samples mapped to the input's
 * (afrec_in_q4()). The tick sees a half's end late by up to 1 ms, and its 6.67 ms halves keep their phase to the 1 ms
 * ticks (a third of a ms apart: the least of many no better than 0.33 ms), so with precise_clock the task watches for
 * one half's end in EDGE_EVERY (spinning ~0.6 ms): its time to some us.
 */

#include <string.h>

#include "FreeRTOS.h"
#include "task.h"
#include "modem.h"
#include "systime.h"
#include "vocoder.h"
#include "p25_phy.h"
#include "dmr_compat.h"
#include "afrx.h"

#define CLOCK_EDGES 32   // the samples' clock from the last this many halves' ends timed ...
#define EDGE_EVERY  8    // ... one in this many (32 x 8 x 6.67 ms: 1.7 s)
#define STACK_WORDS 2304 // 9 KB: frame decoding and our AMBE decoder (NXDN, DMR); the AMBE encoder ~6.5 KB (NXDN, DMR
                         // transmit); Codec 2 decoding ~3.5 KB, encoding ~2 KB (M17). 7 KB overflowed with DMR's
                         // transmit (2026-11-20: the flags below the stack overwritten, the receiver stopped);
                         // afrx_debug[4]: the least of it left unused, measured

static StaticTask_t task_tcb;
static StackType_t task_stack[STACK_WORDS];
static TaskHandle_t task;
static const afrx_ops_t *volatile current;
static volatile bool running;
static volatile bool busy; // the task is using the receiver (its overlay)
static volatile bool tx_want, tx_busy;
static uint64_t clk_samples;          // samples given to the receiver since receive_again()
static uint32_t clk_off[CLOCK_EDGES]; // each half's end timed, less its input samples' time (625 / 24 us each)
static uint32_t clk_n;                // offsets in clk_off since receive_again()
static uint32_t clk_halves;           // halves since the last timed
static uint32_t clk_lost;             // samples lost since receive_again() (the ring full: the receiver's index behind)
static uint32_t lost_at_start;        // afrec_stats[1] then
static int16_t half[256]; // off the stack
// over the cable: [0] running | busy << 1 | tx_want << 2 | tx_busy << 3 | a receiver set << 4; [1] the recording not
// started again after a transmission; [2] transmissions; [3] stops; [4] the stack never used (bytes, the least seen);
// [5] the time in the receivers' samples() (us, all of them: their CPU load)
volatile uint32_t afrx_debug[6] = {0, 0, 0, 0, UINT32_MAX, 0};

// the stack's bytes still as FreeRTOS filled them (0xA5) from its bottom. Once a second: the walk over the unused
// part took ~0.4 ms, every 1 ms with precise_clock 40 % of the CPU, the UI starved (the DMR scan at 4 steps a
// second, #262). Bytes once written stay written, so the deepest use is still found, only later
#define STACK_CHECK_MS 1000

static void stack_check(void)
{
    static TickType_t last;
    TickType_t now = xTaskGetTickCount();
    if ((now - last) < pdMS_TO_TICKS(STACK_CHECK_MS)) {
        return;
    }
    last = now;

    const uint8_t *p = (const uint8_t *)task_stack;
    uint32_t n = 0;
    while ((n < sizeof(task_stack)) && (p[n] == 0xA5)) {
        n++;
    }
    if (n < afrx_debug[4]) {
        afrx_debug[4] = n;
    }
}

static void debug_state(void)
{
    afrx_debug[0] = (uint32_t)running | ((uint32_t)busy << 1) | ((uint32_t)tx_want << 2) | ((uint32_t)tx_busy << 3) |
                    ((uint32_t)(current != NULL) << 4);
}

static void receive_again(const afrx_ops_t *o)
{
    clk_samples = 0;
    clk_n = 0;
    clk_halves = 0;
    clk_lost = 0;
    lost_at_start = afrec_stats[1];
    o->rx_init();
    if (o->play) {
        voice_play_start(o->play);
    }
}

static volatile bool data_want;

// the recording on for the receiver (the DMR engine standing aside from then on)
static bool rec_start(const afrx_ops_t *o)
{
    return afrec_start(o->bw, o->rate);
}

// the PTT's transmission (send: o->transmit) or a data transmission (o->data): the recording and the playback off
static void transmit(const afrx_ops_t *o, void (*send)(void))
{
    tx_busy = true;
    if (o->end_call) {
        o->end_call();
    }
    voice_play_stop();
    afrec_stop();
    afrx_debug[2]++;
    debug_state();
    send();
    stack_check();
    if (!rec_start(o)) {
        afrx_debug[1]++;
    }
    afrec_ring(o->ring, o->ring_n);
    receive_again(o);
    tx_busy = false;
}

// precise_clock: a half's end due before the next poll (one in EDGE_EVERY) watched for, timed
static void clock_edge(void)
{
    if (clk_halves < EDGE_EVERY) {
        return;
    }
    int32_t until = (int32_t)(afrec_edge_due_us() - systime_get_us());
    if ((until < 0) || (until > 1100)) {
        return;
    }
    uint32_t us;
    uint64_t in_end;
    if (!afrec_edge(&us, &in_end)) {
        return;
    }
    clk_off[clk_n % CLOCK_EDGES] = us - (uint32_t)((in_end * 625u) / 24u);
    clk_n++;
    clk_halves = 0;
}

static void task_main(void *arg)
{
    (void)arg;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1));
        debug_state();
        busy = true;
        const afrx_ops_t *o = current;
        if (!running || !o) {
            busy = false;
            continue;
        }
        if (o->precise_clock) {
            clock_edge();
        }
        if (tx_want && o->transmit && (!o->tx_ready || o->tx_ready())) {
            transmit(o, o->transmit);
        }
        if (data_want && o->data && (!o->tx_ready || o->tx_ready())) {
            data_want = false;
            transmit(o, o->data);
        }
        const afrx_stats_t *s = &o->stats;
        uint32_t lost = afrec_stats[1] - lost_at_start;
        if (lost != clk_lost) {
            if (s->missed) {
                *s->missed += lost - clk_lost;
            }
            clk_lost = lost;
        }
        int n;
        bool half_end;
        while (running && ((n = afrec_read(half, &half_end)) > 0)) {
            uint32_t t0 = systime_get_us();
            if (half_end) {
                clk_halves++;
                if (s->halves) {
                    (*s->halves)++;
                }
            }
            clk_samples += (uint32_t)n;
            o->samples(half, n);
            uint32_t took = systime_get_us() - t0;
            afrx_debug[5] += took;
            if (s->busy_us_sum) {
                *s->busy_us_sum += took;
            }
            if (s->busy_us_max && (took > *s->busy_us_max)) {
                *s->busy_us_max = took;
            }
        }
        if (running && o->poll) {
            o->poll();
        }
        stack_check();
        busy = false;
    }
}

bool afrx_start(const afrx_ops_t *ops)
{
    if (running) {
        return current == ops;
    }
    if (!task) {
        task = xTaskCreateStatic(task_main, "afrx", STACK_WORDS, NULL, tskIDLE_PRIORITY + 3, task_stack, &task_tcb);
    }
    // the modem to FM recording first: the DMR engine stands aside from then on, then the state into the overlay
    if (!rec_start(ops)) {
        return false;
    }
    vTaskDelay(pdMS_TO_TICKS(5));
    overlay_claim(ops->overlay);
    afrec_ring(ops->ring, ops->ring_n); // in the overlay now claimed
    tx_want = false;
    data_want = false; // a request left by the receiver before (dmr_soft.c: waiting for its repeater) is not this one's
    current = ops;
    receive_again(ops);
    running = true;
    return true;
}

void afrx_stop(void)
{
    const afrx_ops_t *o = current;
    if (!running || !o) {
        return;
    }
    running = false;
    afrx_debug[3]++;
    while (busy) { // the task done with the overlay
        vTaskDelay(1);
    }
    voice_play_stop();
    afrec_stop();
    if (o->end_call) {
        o->end_call();
    }
    overlay_release(); // o->overlay, or another its receiver claimed since (YSF VW)
    current = NULL;
}

volatile uint32_t afrx_clock[2]; // the last afrx_sample_us(): its offsets, their spread (us)

bool afrx_sample_us(uint32_t at, uint32_t *us)
{
    uint32_t n = (clk_n < CLOCK_EDGES) ? clk_n : CLOCK_EDGES;
    if (n < 3) {
        return false;
    }
    uint32_t best = clk_off[0], worst = clk_off[0];
    for (uint32_t i = 1; i < n; i++) {
        if ((int32_t)(clk_off[i] - best) < 0) {
            best = clk_off[i];
        }
        if ((int32_t)(clk_off[i] - worst) > 0) {
            worst = clk_off[i];
        }
    }
    afrx_clock[0] = clk_n;
    afrx_clock[1] = worst - best;
    // at in full from the samples counted here (and those the ring lost: the receiver never had them); before the
    // start negative
    uint64_t have = clk_samples + clk_lost;
    int64_t full = (int64_t)(have << 4) - (int32_t)((uint32_t)(have << 4) - (at + (clk_lost << 4)));
    *us = best + (uint32_t)((afrec_in_q4(full) * 625) / 384); // input samples Q4 x 625 / 24 us
    return true;
}

bool afrx_running(const afrx_ops_t *ops)
{
    return running && (current == ops);
}

void afrx_ptt(bool on)
{
    tx_want = on;
}

void afrx_data(void)
{
    data_want = true;
}

bool afrx_ptt_held(void)
{
    return tx_want && running;
}

bool afrx_transmitting(void)
{
    return tx_want || tx_busy;
}

void afrx_fifo_prepare(uint32_t mod_scale)
{
    sound_mic_start();
    p25_phy_tx_reset();
    modem_set_mod_scale(mod_scale);
}

bool afrx_fifo_key(bool low_power)
{
    return p25_phy_tx_begin(low_power) == 0;
}

bool afrx_fifo_key_at(bool low_power, uint32_t at)
{
    return p25_phy_tx_begin_at(low_power, at) == 0;
}

uint32_t afrx_fifo_finish(bool keyed)
{
    uint32_t underruns = 0;
    if (keyed) {
        p25_phy_tx_pad(); // the last block whole: sent
        while ((p25_phy_tx_level() >= P25_PHY_BLOCK_BYTES * 4) && (p25_phy_tx_underrun < 10)) {
            vTaskDelay(pdMS_TO_TICKS(5));
        }
        vTaskDelay(pdMS_TO_TICKS(60)); // the last blocks out of the modem
        p25_phy_tx_end();
        underruns = p25_phy_tx_underrun;
    }
    modem_set_mod_scale(MODEM_MOD_SCALE_ONE);
    soundStopMicCapture();
    return underruns;
}
