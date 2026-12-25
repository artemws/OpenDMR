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

// The SSTV receiver (#662): the decoder (sstv_demod.c) on the APRS receiver's recording (aprs_radio.c: FM through
// the baseband at 8 kHz), each image's frames into the flash's received slot (sstv_store.h) by a task of its own, as they
// come. On while asked (sstv_rx_want()): the APRS receiver then runs on any FM channel (radio_aprs_receive()).
#ifndef SSTV_RX_H
#define SSTV_RX_H

#include <stdbool.h>
#include <stdint.h>

#include "sstv_modes.h"

typedef enum {
    SSTV_RX_OFF,       // the receiver not running (not FM, transmitting, scanning)
    SSTV_RX_LISTENING, // waiting for a VIS header
    SSTV_RX_RECEIVING, // an image coming
} sstv_rx_state;

typedef struct {
    sstv_rx_state state;
    sstv_mode mode;      // the image's (receiving, or the last one)
    uint16_t frames;     // the mode's
    uint16_t decoded;    // frames decoded so far
    uint16_t stored;     // frames in the flash so far
    uint8_t sync;        // the last syncs found, %
    int16_t offset;      // the tone's offset, Hz
    uint32_t images;     // images begun since the start (a new one: the screen starts over)
    uint32_t dropped;    // frames lost (the flash behind)
} sstv_rx_status_t;

void sstv_rx_init(void);         // at start: the writer's task
void sstv_rx_want(uint8_t who, bool on); // who: SSTV_RX_WHO_x bits
#define SSTV_RX_WHO_SCREEN 0x01
#define SSTV_RX_WHO_CABLE  0x02
bool sstv_rx_wanted(void);
void sstv_rx_status(sstv_rx_status_t *s);

// For the APRS receiver (aprs_radio.c, its task): its state from scratch, its samples, its stop
void sstv_rx_start(void);
void sstv_rx_samples(const int16_t *x, int n);
void sstv_rx_stop(void);

#endif
