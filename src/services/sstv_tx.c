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
 * OpenDMR, service: the SSTV sender (#662), sstv_tx.h. The task keys the radio (radio_transmit_plain()), claims the
 * overlay RAM, loads the first two frames' records, switches the FM path to the baseband and starts TIMER4 at the
 * baseband's 8 kHz (as ssb_tx.c: one sample a tick into the half of the TX RAM the CPU may write, FM_ADDR_SW's turn
 * over puts it back in step); then it reads each next record from the flash while the one before plays. The
 * interrupt stops by itself once the radio stops transmitting (the PTT, a power off): rs.is_transmitting goes false
 * before the radio task starts the APRS receiver again, which also waits for sstv_tx_running() (radio_rx.c).
 */

#include <string.h>

#include "FreeRTOS.h"
#include "task.h"
#include "hw.h"
#include "hal.h"
#include "modem.h"
#include "codeplug.h"
#include "radio.h"
#include "vocoder.h"
#include "sstv_store.h"
#include "sstv_txgen.h"
#include "sstv_tx.h"

#define OVERLAY_BSS   __attribute__((section(".sstv_tx_bss"))) // ckcpu.ld .sstv_tx
#define TIMER_BLOCK   3 // TIMER4 (ssb_tx.c: never both, radio_fm_baseband() refuses while SSB runs)
#define IRQ_TIMER4    4
#define TIMER_HZ      8000
#define HALF          MODEM_FM_RAM_HALF
#define TASK_PRIORITY 3 // above the UI: the records read in time
#define KEY_WAIT_MS   2000
#define TAIL_MS       100 // the TX RAM played out after the last sample
#define POLL_MS       10
#define FLAG4_WIDE    0x02 // codeplug_channel_t flag4 (radio_internal.h)

volatile int16_t sstv_tx_amp_wide = 6000;   // 4.0 kHz (measured 2026-12-22: 1.50 units a Hz, wide and narrow alike)
volatile int16_t sstv_tx_amp_narrow = 3800; // 2.5 kHz

static sstv_txgen gen OVERLAY_BSS;

static struct {
    volatile bool running; // the interrupt's
    int last_half;
    int write_half;
    uint16_t write_pos;
} irq;

static volatile sstv_tx_status_t status;
static volatile bool cancel;
static volatile bool busy; // a sending from sstv_tx_send() until the overlay is released
static volatile int job_slot;
static TaskHandle_t task;
static StaticTask_t task_tcb;
static StackType_t task_stack[256];

static void timer_stop(void)
{
    TIMER_CONTROL(TIMER_BLOCK) = 0;
    irq.running = false;
}

static void RAM_CODE tick(void)
{
    (void)TIMER_EOI(TIMER_BLOCK);
    if (!irq.running) {
        return;
    }
    if (!radio_is_transmitting()) { // ended by another: the overlay RAM no longer touched from here
        timer_stop();
        return;
    }
    int half = modem_fm_ram_cpu_half();
    if ((half >= 0) && (half != irq.last_half)) { // the baseband starts playing the other half
        irq.last_half = half;
        irq.write_half = half;
        irq.write_pos = 0;
    }
    if ((irq.last_half < 0) || (irq.write_pos >= HALF)) {
        return;
    }
    modem_fm_ram_put((uint32_t)(irq.write_half * HALF + irq.write_pos), sstv_txgen_sample(&gen));
    irq.write_pos++;
}

static void timer_start(void)
{
    irq.last_half = -1;
    irq.write_half = 0;
    irq.write_pos = 0;
    irq_register(IRQ_TIMER4, tick);
    TIMER_CONTROL(TIMER_BLOCK) = 0x02; // reload mode
    TIMER_LOADCOUNT(TIMER_BLOCK) = clock_apb_hz / TIMER_HZ - 1;
    irq.running = true;
    TIMER_CONTROL(TIMER_BLOCK) |= 0x01;
}

// The records the generator wants next, from the flash; false: the transmission ended meanwhile
static bool load_ahead(int slot)
{
    int k;
    while ((k = sstv_txgen_wanted(&gen)) >= 0) {
        if (!radio_is_transmitting() || cancel) {
            return false;
        }
        if (!sstv_store_record(slot, gen.m, k, gen.rec[k & 1])) {
            memset(gen.rec[k & 1], 0x80, gen.m->record); // unreadable: grey
        }
        gen.ready[k & 1] = k + 1;
    }
    return true;
}

static bool channel_wide(bool *wide)
{
    static codeplug_channel_t channel; // not on the task's stack

    if (!radio_get_channel(&channel) || (channel.mode != CODEPLUG_MODE_FM)) {
        return false;
    }
    *wide = (channel.flag4 & FLAG4_WIDE) != 0;
    return true;
}

static sstv_tx_result send(int slot)
{
    sstv_slot_info info;
    bool wide;

    if (!sstv_store_info(slot, &info) || !info.valid) {
        return SSTV_TX_NO_IMAGE;
    }
    if (!channel_wide(&wide) || (radio_tx_check() != RADIO_TX_OK) || radio_is_transmitting()) {
        return SSTV_TX_REFUSED;
    }
    status.mode = info.mode;
    status.frames = info.frames;
    status.sent = 0;
    status.late = 0;
    status.state = SSTV_TX_KEYING;

    radio_transmit_plain();
    for (int ms = 0; !radio_is_transmitting(); ms += POLL_MS) {
        if (cancel || (ms >= KEY_WAIT_MS)) {
            radio_transmit(false);
            return cancel ? SSTV_TX_CANCELLED : SSTV_TX_REFUSED;
        }
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
    }
    overlay_claim(OVERLAY_SSTV_TX); // the APRS receiver stopped by transmit_on(), waiting for us
    sstv_txgen_init(&gen, info.mode, wide ? sstv_tx_amp_wide : sstv_tx_amp_narrow);
    sstv_tx_result result = SSTV_TX_CANCELLED;
    if (load_ahead(slot) && radio_fm_baseband(true)) {
        status.state = SSTV_TX_SENDING;
        timer_start();
        while (load_ahead(slot) && irq.running) {
            status.sent = (uint16_t)sstv_txgen_progress(&gen);
            status.late = gen.late;
            if (sstv_txgen_done(&gen)) {
                vTaskDelay(pdMS_TO_TICKS(TAIL_MS));
                result = SSTV_TX_DONE;
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(POLL_MS));
        }
    }
    timer_stop();
    status.sent = (uint16_t)sstv_txgen_progress(&gen);
    status.late = gen.late;
    radio_fm_baseband(false);
    radio_transmit(false);
    overlay_release();
    return result;
}

static void task_main(void *arg)
{
    (void)arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        if (!busy) {
            continue;
        }
        sstv_tx_result result = send(job_slot);
        status.result = result;
        status.state = SSTV_TX_IDLE;
        busy = false;
    }
}

void sstv_tx_init(void)
{
    task = xTaskCreateStatic(task_main, "sstvtx", sizeof(task_stack) / sizeof(task_stack[0]), NULL, TASK_PRIORITY,
                             task_stack, &task_tcb);
}

bool sstv_tx_send(int slot)
{
    if (busy || !task || (slot < 0) || (slot >= SSTV_SLOTS)) {
        return false;
    }
    cancel = false;
    job_slot = slot;
    busy = true;
    status.sendings++;
    xTaskNotifyGive(task);
    return true;
}

void sstv_tx_cancel(void)
{
    cancel = true;
}

bool sstv_tx_running(void)
{
    return busy;
}

void sstv_tx_status(sstv_tx_status_t *s)
{
    taskENTER_CRITICAL();
    memcpy(s, (const void *)&status, sizeof(*s));
    taskEXIT_CRITICAL();
}
