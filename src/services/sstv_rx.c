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
 * OpenDMR, service: the SSTV receiver (#662), sstv_rx.h. The decoder and a ring of what it gives (an image's start,
 * its frames' records, its end) in the APRS receiver's overlay RAM; the decoder puts into the ring (the receiver's task
 * never waits for the flash: a full ring drops the frame), the writer task takes from it into the flash's received slot
 * (sstv_store.c: its sectors erased ahead), each record programmed from the ring itself. The ring holds 5 s of
 * Robot 36, more of the slower modes: an erase (up to 0.4 s) never loses a frame. Stopping, the writer gets the ring's
 * rest first (at most STOP_WAIT_MS): the overlay RAM is another's after.
 */

#include <string.h>

#include "FreeRTOS.h"
#include "task.h"
#include "datetime.h"
#include "radio.h"
#include "sstv_demod.h"
#include "sstv_store.h"
#include "sstv_rx.h"

#define OVERLAY_BSS   __attribute__((section(".aprs_bss"))) // the APRS receiver's overlay RAM (ckcpu.ld .aprs_rx)
#define RING          16384 // bytes, a power of two
#define TASK_PRIORITY 1
#define STOP_WAIT_MS  500

enum { ENTRY_PAD, ENTRY_BEGIN, ENTRY_FRAME, ENTRY_END };

// An entry in the ring: never across its end (the writer programs a record from where it is), a multiple of 8 bytes
// (the room left at the end a head's at least: ENTRY_PAD over it)
typedef struct {
    uint8_t kind;
    uint8_t value;   // BEGIN: the mode; END: SSTV_END_x
    uint16_t frame;  // FRAME: its index; BEGIN: the offset (Hz)
    uint32_t length; // the bytes after this head
} entry_head;

static sstv_demod demod OVERLAY_BSS;
static uint8_t ring[RING] __attribute__((aligned(8))) OVERLAY_BSS;
static volatile uint32_t head;      // bytes put (the decoder's), counted on past RING
static volatile uint32_t tail;      // bytes taken (the writer's)
static volatile bool running;       // the decoder on the receiver's samples; the ring in use
static volatile bool writer_busy;   // the writer between its taking and its tail moved
static volatile uint8_t wanted;
static volatile sstv_rx_status_t status;

static TaskHandle_t task;
static StaticTask_t task_tcb;
static StackType_t task_stack[256];

#define ENTRY_SIZE(length) (sizeof(entry_head) + (((length) + 7u) & ~7u))

// An entry into the ring for the writer; false: no room (dropped)
static bool put(uint8_t kind, uint8_t value, uint16_t frame, const uint8_t *data, uint32_t length)
{
    uint32_t size = ENTRY_SIZE(length);
    uint32_t at = head & (RING - 8); // head a multiple of 8
    uint32_t pad = (RING - at < size) ? (RING - at) : 0;

    if (RING - (head - tail) < pad + size) {
        return false;
    }
    if (pad) {
        entry_head *h = (entry_head *)&ring[at];
        h->kind = ENTRY_PAD;
        h->length = pad - sizeof(entry_head);
        at = 0;
    }
    entry_head *h = (entry_head *)&ring[at];
    h->kind = kind;
    h->value = value;
    h->frame = frame;
    h->length = size - sizeof(entry_head);
    if (length) {
        memcpy(h + 1, data, length);
    }
    head += pad + size;
    if (task) {
        xTaskNotifyGive(task);
    }
    return true;
}

static void on_start(void *ctx, sstv_mode mode, int16_t offset)
{
    (void)ctx;
    status.mode = mode;
    status.frames = (uint16_t)sstv_frames(sstv_mode_get(mode));
    status.decoded = 0;
    status.stored = 0;
    status.offset = offset;
    status.state = SSTV_RX_RECEIVING;
    status.images++;
    (void)put(ENTRY_BEGIN, (uint8_t)mode, (uint16_t)offset, NULL, 0);
}

static void on_frame(void *ctx, int frame, const uint8_t *record)
{
    (void)ctx;
    status.decoded = (uint16_t)(frame + 1);
    status.sync = demod.sync_quality;
    status.offset = demod.offset;
    if (!put(ENTRY_FRAME, 0, (uint16_t)frame, record, demod.info->record)) {
        status.dropped++;
    }
}

static void on_end(void *ctx, bool complete)
{
    (void)ctx;
    status.state = SSTV_RX_LISTENING;
    (void)put(ENTRY_END, complete ? SSTV_END_COMPLETE : SSTV_END_EARLY, 0, NULL, 0);
}

static void writer_task(void *arg)
{
    static sstv_store_writer w;
    bool open = false;

    (void)arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(200));
        while (head != tail) {
            writer_busy = true;
            const entry_head *h = (const entry_head *)&ring[tail & (RING - 8)];
            switch (h->kind) {
            case ENTRY_BEGIN:
                open = sstv_store_begin(&w, SSTV_SLOT_RX, (sstv_mode)h->value, datetime_now(), radio_rx_frequency(),
                                        (int16_t)h->frame);
                break;
            case ENTRY_FRAME:
                if (open && sstv_store_put(&w, h->frame, (const uint8_t *)(h + 1))) {
                    status.stored = (uint16_t)(h->frame + 1);
                }
                break;
            case ENTRY_END:
                if (open) {
                    (void)sstv_store_end(&w, h->value);
                }
                open = false;
                break;
            default: // ENTRY_PAD
                break;
            }
            tail += sizeof(entry_head) + h->length;
            writer_busy = false;
        }
    }
}

void sstv_rx_init(void)
{
    task = xTaskCreateStatic(writer_task, "sstv", sizeof(task_stack) / sizeof(task_stack[0]), NULL, TASK_PRIORITY,
                             task_stack, &task_tcb);
}

void sstv_rx_want(uint8_t who, bool on)
{
    taskENTER_CRITICAL();
    wanted = on ? (uint8_t)(wanted | who) : (uint8_t)(wanted & ~who);
    taskEXIT_CRITICAL();
    radio_aprs_receive(RADIO_APRS_RX_SSTV, wanted != 0);
}

bool sstv_rx_wanted(void)
{
    return wanted != 0;
}

void sstv_rx_status(sstv_rx_status_t *s)
{
    taskENTER_CRITICAL();
    memcpy(s, (const void *)&status, sizeof(*s));
    taskEXIT_CRITICAL();
}

// The decoder from scratch (the receiver's task); wanted again later: from its next samples
static void decoder_start(void)
{
    head = tail = 0;
    sstv_demod_init(&demod, on_start, on_frame, on_end, NULL);
    status.state = SSTV_RX_LISTENING;
    running = true;
}

void sstv_rx_start(void)
{
    running = false; // the overlay RAM afresh: the ring and the decoder not there yet
    if (wanted) {
        decoder_start();
    }
}

void sstv_rx_samples(const int16_t *x, int n)
{
    if (running != (wanted != 0)) { // asked on or off while the receiver runs
        if (!running) {
            if ((head == tail) && !writer_busy) { // the writer done with an image ended before
                decoder_start();
            }
        } else {
            sstv_demod_stop(&demod); // an image coming: ended early
            running = false;
            status.state = SSTV_RX_OFF; // the writer takes the ring's rest (the RAM stays the receiver's)
            return;
        }
    }
    if (running) {
        sstv_demod_samples(&demod, x, n);
    }
}

void sstv_rx_stop(void)
{
    if (!running) {
        return;
    }
    sstv_demod_stop(&demod); // an image coming: ended early (its END into the ring)
    running = false;
    status.state = SSTV_RX_OFF;
    for (int ms = 0; (ms < STOP_WAIT_MS) && ((head != tail) || writer_busy); ms += 10) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    head = tail; // what is left lost: the RAM is another's from now
}
