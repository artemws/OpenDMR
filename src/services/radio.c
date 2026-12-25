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
 * OpenDMR, service: the radio. The task and the API here; its parts in radio_rx.c, radio_tx.c, radio_rf.c,
 * radio_vox.c, radio_eco.c and radio_aprs.c (radio_internal.h).
 *
 * The API records what is asked (a channel, the PTT, a beacon) and wakes the task. The task waits for that or 25 ms;
 * each pass hands the requests to the state machine (radio_fsm.h: it decides, the calls here act), then the receive
 * work: the squelch or the DMR signal, the VOX, the receive beeps, the power saving.
 */

#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "hw.h"
#include "hal.h"
#include "trx.h"
#include "systime.h"
#include "modem.h"
#include "factory_cal.h"
#include "codeplug.h"
#include "dmr.h"
#include "radio_fsm.h"
#include "radio_internal.h"
#include "p25_radio.h"

#define RADIO_TASK_PRIORITY 4
#define SCAN_SAMPLE_MS      5 // scanning a digital channel: the signal read this often (radio_scan_peak())

static StaticTask_t task_tcb;
static StackType_t task_stack[256];
static TaskHandle_t task;

radio_shared_t rs;

/* The state machine (radio_fsm.c; the OpenDM32 notes' radio_task.html).

   The machine decides; this file acts. Each pass of radio_task hands the machine what was asked, and the machine
   calls back the functions below (the table FSM_OPS) to start or stop a transmission, change the channel, send the
   beacon. All of it runs in radio_task only, so nothing here needs a lock. */

static rfsm_t fsm;

// The backend of the transmission on: chosen when it starts (fsm_tx_begin()), used to stop and end it
static const tx_backend_t *tx_on;

// Set when the beacon frame has gone out (fsm_beacon_send()); fsm_pass() then tells the machine RFSM_TX_DONE
static bool beacon_done;

/* The machine's questions */

// May this kind of transmission start? The checks on the channel tuned (receive only, mode, band), then its backend's
static bool fsm_can_transmit(rfsm_tx_kind_t kind, uint16_t id)
{
    (void)id;
    if (tx_check(&rs.channel, rs.has_channel) != RADIO_TX_OK) {
        return false;
    }
    return (rs.tx[kind] != NULL) && rs.tx[kind]->can_start();
}

static bool fsm_on_dmr_channel(void)
{
    return rs.dmr_running;
}

// Someone on the channel: a beacon or a burst waits for it to be free. On the beacon's own frequency the noise only
// (radio_aprs.c); on a DMR channel a call heard or followed by the engine; else the squelch (held open: the noise,
// rx_carrier_busy())
static bool fsm_channel_busy(void)
{
    if (aprs_tuned_away()) {
        return aprs_channel_busy();
    }
    if (rs.dmr_running) {
        return rs.audio_needs_amp || dmr_channel_busy();
    }
    return rx_carrier_busy();
}

// How long a beacon or a burst waits for a free channel
static uint32_t fsm_listen_ms(rfsm_tx_kind_t kind)
{
    return (kind == RFSM_TX_KIND_DATA) ? data_listen_ms() : aprs_listen_ms();
}

/* The machine's actions */

// A transmission starts, ends (the PTT released: the backend finishes sending), is over
static void fsm_tx_begin(rfsm_tx_kind_t kind)
{
    tx_on = rs.tx[kind];
    p25_ev_log(29, (uint16_t)kind); // the delay log (p25_radio.c): a transmission begins, any mode
    tx_on->start();
}

static void fsm_tx_ending(void)
{
    tx_on->stop();
}

static void fsm_tx_end(void)
{
    tx_on->finished();
}

static void fsm_apply_channel(void)
{
    apply_channel();
}

// The beacon frame, sent at once (its timing is strict); the transmitter is already on
static void fsm_beacon_send(uint16_t id)
{
    (void)id;
    aprs_frame();
    beacon_done = true;
}

// The beacon's own frequency tuned while it listens, and back after
static void fsm_beacon_tune(uint16_t id)
{
    (void)id;
    aprs_tune();
}

static void fsm_restore(void)
{
    aprs_restore();
}

// The data burst handed to the engine (the transmit entry done); its end or fault seen in fsm_pass()
static void fsm_data_send(uint16_t id)
{
    (void)id;
    data_start();
}

static void fsm_data_clear(void)
{
    data_cancel();
}

// The result of a request (sent, busy, refused, ...) for radio_result(); the id tells whose
static void fsm_notify(uint16_t id, rfsm_result_t result)
{
    if (id & RADIO_ID_DATA) {
        data_finished(id, radio_result_of(result));
    } else {
        aprs_finished(id, radio_result_of(result));
    }
}

// The PTT refused: nothing to do, the transmit screen shows why (radio_tx_check())
static void fsm_ptt_refused(void)
{
}

/* The work of each tick (25 ms), by state: the machine calls receive_work() in RX, SCAN and BEACON_LISTEN,
   transmit_work() in TX_VOICE, TX_ENDING and DATA_SEND (none in BEACON_SEND: the frame goes out in one call) */

// The signal: the squelch in FM / AM / SSB (not while transmitting), the S meter in DMR / P25 / NXDN; nothing while
// the power saving has the receiver off, nor on the beacon's own frequency (its busy check reads the noise only: the
// squelch would open the speaker there)
static void read_signal(void)
{
    if (eco_rx_off() || aprs_tuned_away()) {
        return;
    }
    if (is_analog() && !rs.is_transmitting) {
        squelch_check();
    } else if (rs.dmr_running) {
        dmr_signal();
    }
}

// Receiving: the VOX, the signal, the receive end beep, the power saving
static void receive_work(void)
{
    vox_pass();
    read_signal();
    rx_beep_end_check();
    quiet_check();
    broadcast_check();
    aprs_rx_update();
    eco_tick();
    standby_led_pass();
}

// Transmitting: the tones asked (radio_tx_signal(): DTMF and the like), then as receiving (the VOX releases the PTT,
// the power saving stays off)
static void transmit_work(void)
{
    tx_signal_update();
    receive_work();
}

static const rfsm_ops_t FSM_OPS = {
    // questions
    .can_transmit = fsm_can_transmit,
    .on_dmr_channel = fsm_on_dmr_channel,
    .channel_busy = fsm_channel_busy,
    .now_ms = systime_get_ms,
    .listen_ms = fsm_listen_ms,
    // a transmission
    .tx_begin = fsm_tx_begin,
    .tx_ending = fsm_tx_ending,
    .tx_end = fsm_tx_end,
    .ptt_refused = fsm_ptt_refused,
    // the channel
    .apply_channel = fsm_apply_channel,
    // the beacon
    .beacon_tune = fsm_beacon_tune,
    .beacon_send = fsm_beacon_send,
    .restore = fsm_restore,
    // data bursts
    .data_send = fsm_data_send,
    .data_clear = fsm_data_clear,
    // each tick
    .rx_work = receive_work,
    .scan_work = receive_work,
    .tx_work = transmit_work,
    .ending_work = transmit_work,
    // a request's result
    .notify = fsm_notify,
};

/* One pass of the machine, in three parts, in this order:
   1. what was asked: the scan's level, a beacon request, a data burst, the PTT's level;
   2. the tick: the state's work (receive_work() / transmit_work(), a beacon or burst listening for a free channel,
      the data timeout);
   3. what came of it: a transmission over, a data burst ended or failed.
   The PTT before the tick: a PTT pressed while the beacon listens wins, the beacon is given up before the tick could
   start sending it. The results after the tick: the tick sends the beacon frame, the same pass ends it. */
static void fsm_pass(void)
{
    uint16_t id;

    // 1. what was asked
    rfsm_scan(&fsm, scan_blocks_tx()); // the dual watch held for a beacon (aprs.c): it goes, on the selected path
    if (aprs_take_request(&id)) {
        rfsm_event(&fsm, RFSM_BEACON_REQ, id);
    }
    if (data_take_request(&id)) {
        rfsm_event(&fsm, RFSM_DATA_REQ, id);
    }
    rfsm_ptt(&fsm, rs.ptt_down);

    // 2. the tick
    rfsm_event(&fsm, RFSM_TICK, 0);

    // 3. a transmission over: the beacon frame sent, the PTT's backend done sending its last frames, the burst's end
    if (beacon_done) {
        beacon_done = false;
        rfsm_event(&fsm, RFSM_TX_DONE, 0);
    }
    if ((fsm.state == RFSM_TX_ENDING) && !tx_on->sending()) {
        rfsm_event(&fsm, RFSM_TX_DONE, 0);
    }
    if (fsm.state == RFSM_DATA_SEND) {
        if (data_failed()) {
            rfsm_event(&fsm, RFSM_FAULT, 0);
        } else if (data_ended()) {
            rfsm_event(&fsm, RFSM_DATA_DONE, fsm.current);
        }
    }
}

/* The task. It sleeps until radio_wake() or SAMPLE_MS (25 ms), then makes a pass, in this order:
   1. a new channel to the machine (applied now, or after a transmission);
   2. scanning a digital channel: a signal reading (see below);
   3. the machine's pass (fsm_pass(), above): the requests, the tick with the state's work (receive_work() /
      transmit_work(): the tones, the VOX, the signal, the receive end beep, the power saving), the results.
   Scanning a digital channel it wakes every SCAN_SAMPLE_MS (5 ms) to read the signal, a DMR burst being on the air
   only 27.5 ms of every 60; step 3 still runs every 25 ms only. */
static void radio_task(void *arg)
{
    TickType_t last_full_pass = 0;

    (void)arg;

    for (;;) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(radio_detect_wait_ms(
                                     radio_sweep_wait_ms(scan_sampling() ? SCAN_SAMPLE_MS : SAMPLE_MS))));

        // 1. a new channel
        bool applied = rs.has_new_channel;

        if (applied) {
            rs.p25_follow_pending = false;
            rfsm_event(&fsm, RFSM_CHANNEL, 0);
        } else if (rs.p25_follow_pending) {
            p25_follow_apply();
        }
        uint32_t retune = rs.tx_retune;

        if (retune != 0) {
            rs.tx_retune = 0;
            transmit_retune(retune);
        }

        // The spectrum: a point at every wake, the machine waiting (radio_sweep.c)
        if (radio_sweep_work(applied)) {
            continue;
        }
        // Frequency detection: hunting at every wake, the machine waiting (radio_detect.c)
        if (radio_detect_work(applied)) {
            continue;
        }

        // 2. scanning a digital channel: a reading at every wake, the rest only once SAMPLE_MS has gone by
        if (scan_sampling()) {
            scan_sample();
            if ((xTaskGetTickCount() - last_full_pass) < pdMS_TO_TICKS(SAMPLE_MS)) {
                continue;
            }
        }
        last_full_pass = xTaskGetTickCount();

        // 3. the state machine
        fsm_pass();
    }
}

/* The API */

void radio_wake(void)
{
    if (task) {
        xTaskNotifyGive(task);
    }
}

void radio_init(void)
{
    rs.tx[RFSM_TX_KIND_VOICE] = tx_backend_of(NULL, false);
    rs.tx[RFSM_TX_KIND_BEACON] = tx_backend_beacon();
    rs.tx[RFSM_TX_KIND_DATA] = tx_backend_data();
    gpio_output(PIN_AUDIO_SW, false);
    gpio_output(PIN_AUDIO_AMP, false);
    gpio_output(PIN_PA_VHF, false);
    gpio_output(PIN_PA_UHF, false);
    lna(false, 0);

    factory_cal_init();
    trx_init();
    modem_init();
    trx_post_init();
    modem_pa_drive(0);
    dmr_init();
}

void radio_start(void)
{
    rfsm_init(&fsm, &FSM_OPS);
    task = xTaskCreateStatic(radio_task, "radio", sizeof(task_stack) / sizeof(task_stack[0]), NULL, RADIO_TASK_PRIORITY,
                             task_stack, &task_tcb);
    rf_start();
    dmr_start();
}

void radio_set_channel(const codeplug_channel_t *new_channel)
{
    bool valid = (new_channel != NULL);

    taskENTER_CRITICAL();
    if ((valid != rs.has_requested) || (valid && (memcmp(&rs.requested, new_channel, sizeof(rs.requested)) != 0))) {
        if (valid) {
            memcpy(&rs.requested, new_channel, sizeof(rs.requested));
        }
        rs.has_requested = valid;
        rs.channel_gen++;
        rs.has_new_channel = true;
        rs.p25_follow_pending = false;
    }
    taskEXIT_CRITICAL();
    if (rs.monitor && (!valid || (new_channel->rx_freq != rs.monitor_freq) || (new_channel->mode != rs.monitor_mode))) {
        radio_monitor(NULL);
    }
    if (rs.has_new_channel) {
        radio_wake();
    }
}

void radio_sleep(bool on)
{
    taskENTER_CRITICAL();
    if (on != rs.asleep) {
        rs.asleep = on;
        rs.channel_gen++;
        rs.has_new_channel = true;
    }
    taskEXIT_CRITICAL();
    radio_wake();
}

void radio_retune(void)
{
    taskENTER_CRITICAL();
    if (rs.has_requested) {
        rs.has_new_channel = true; // the same channel again: tune_channel() moves the receiver (only_retuned())
    }
    taskEXIT_CRITICAL();
    radio_wake();
}

void radio_monitor(const codeplug_channel_t *channel)
{
    bool on = (channel != NULL) && codeplug_mode_is_analog(channel->mode);

    if (on) {
        rs.monitor_freq = channel->rx_freq;
        rs.monitor_mode = channel->mode;
    }
    if (on != rs.monitor) {
        rs.monitor = on;
        post_signal(); // the status bar's mark
    }
}

bool radio_monitoring(void)
{
    return rs.monitor;
}

bool radio_monitoring_channel(const codeplug_channel_t *channel)
{
    return rs.monitor && (channel != NULL) && (channel->rx_freq == rs.monitor_freq) &&
           (channel->mode == rs.monitor_mode);
}

// The PTT's level, recorded: the machine decides
void radio_transmit(bool on)
{
    if (on) {
        rs.tx_without_tones = false;
        radio_monitor(NULL);
    }
    rs.ptt_down = on;
    radio_wake();
}

void radio_transmit_plain(void)
{
    radio_monitor(NULL);
    rs.tx_without_tones = true;
    rs.ptt_down = true;
    radio_wake();
}

// The machine's result as the API's
radio_result_t radio_result_of(rfsm_result_t result)
{
    switch (result) {
        case RFSM_SENT: return RADIO_SENT;
        case RFSM_BUSY: return RADIO_BUSY;
        case RFSM_ABANDONED: return RADIO_ABANDONED;
        case RFSM_FAILED: return RADIO_FAILED;
        default: return RADIO_REFUSED; // refused, scanning, the queue full
    }
}

radio_result_t radio_result(radio_request_t request)
{
    if (request == 0) {
        return RADIO_REFUSED;
    }
    return (request & RADIO_ID_DATA) ? data_result(request) : aprs_result(request);
}

// The state machine's state (radio_fsm.h): shown by the test interface
const char *radio_state_name(void)
{
    return rfsm_state_name(fsm.state);
}

bool RAM_CODE radio_is_transmitting(void) // also from the systick interrupt (battery.c)
{
    return rs.is_transmitting;
}

uint32_t radio_rx_frequency(void)
{
    return rs.has_requested ? rs.requested.rx_freq : 0;
}

void radio_tx_retune(uint32_t frequency)
{
    rs.tx_retune = frequency;
    radio_wake();
}

uint32_t radio_tx_frequency(void)
{
    return rs.is_transmitting ? rs.channel.tx_freq : 0;
}

bool radio_get_channel(codeplug_channel_t *out)
{
    bool valid;

    taskENTER_CRITICAL();
    valid = rs.has_requested;
    if (valid) {
        memcpy(out, &rs.requested, sizeof(*out));
    }
    taskEXIT_CRITICAL();
    return valid;
}

bool radio_p25_follow_allowed(void)
{
    codeplug_channel_t channel;
    return (!rs.is_scanning || rs.dual_watch) && radio_get_channel(&channel) && codeplug_channel_p25_trunk(&channel);
}

bool radio_p25_follow_frequency(uint32_t frequency)
{
    if (!codeplug_frequency_is_valid(frequency) || !radio_p25_follow_allowed() || !rs.p25_running ||
        rs.is_transmitting || rs.has_new_channel) {
        return false;
    }

    taskENTER_CRITICAL();
    if (!rs.has_requested || !codeplug_channel_p25_trunk(&rs.requested) ||
        (rs.is_scanning && !rs.dual_watch) || rs.is_transmitting || rs.has_new_channel) {
        taskEXIT_CRITICAL();
        return false;
    }
    rs.p25_follow_frequency = frequency;
    rs.p25_follow_generation = rs.channel_gen;
    rs.p25_follow_pending = true;
    taskEXIT_CRITICAL();
    radio_wake();
    return true;
}
