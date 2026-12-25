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

// The software receivers' common running (all the digital modes, APRS, SSB): the modem records the FM discriminator at
// 38.4 kHz (afrec_start(), p25_phy.c), the 1 ms tick takes it into the receiver's ring at the rate it asked, one task
// gives those samples to the receiver running every 1 ms; the PTT held, the
// receiver's transmission with the playback and the recording off, then receive again. One receiver at a time; its
// state lives in its overlay (claimed while it runs), the task and its stack are shared.
#ifndef AFRX_H
#define AFRX_H

#include <stdbool.h>
#include <stdint.h>

#include "voice_play.h"

// counters kept in the receiver's own (read over the cable), each NULL if it keeps none
typedef struct {
    volatile uint32_t *halves;      // the modem's halves read (6.67 ms each)
    volatile uint32_t *missed;      // samples lost (the ring full: the task late)
    volatile uint32_t *busy_us_max; // the longest a read took
    volatile uint32_t *busy_us_sum;
} afrx_stats_t;

typedef struct {
    uint32_t bw;                     // the recording's FM_BANDWIDTH (AFREC_BW_...)
    int overlay;                     // OVERLAY_AMBE, OVERLAY_M17 (vocoder.h)
    const voice_play_cfg_t *play;    // its playback
    void (*rx_init)(void);           // the receiver's state from scratch (starting, and after transmitting)
    void (*samples)(int16_t *x, int n); // recorded samples, a few at a time (those of 1 ms or more, at most 256)
    void (*poll)(void);              // every few ms after the halves: timeouts (or NULL)
    void (*end_call)(void);          // a call shown ended now (stopping, transmitting; or NULL)
    void (*transmit)(void);          // the PTT held: the transmission, until the PTT is released (afrx_ptt())
    bool (*tx_ready)(void);          // the PTT held: transmit() now (or NULL: at once); false: receiving meanwhile
    bool precise_clock;              // the halves' ends timed to some us (afrx_sample_us()): one in 4 watched for
    uint8_t rate;                    // the samples' rate (AFREC_19K2, AFREC_8K, AFREC_38K4)
    int16_t *ring;                   // the 1 ms tick keeps them in this (the receiver's overlay) until read ...
    uint32_t ring_n;                 // ... samples, a power of 2
    void (*data)(void);              // a data transmission asked (afrx_data()): sent, then back (or NULL)
    afrx_stats_t stats;
} afrx_ops_t;

// Start the receiver (the recording, its overlay, its state, the playback); false: the modem is another's
bool afrx_start(const afrx_ops_t *ops);
// Stop it (from the radio task): returns once the task has left the receiver alone
void afrx_stop(void);
bool afrx_running(const afrx_ops_t *ops);
// The PTT for the receiver running: held, its transmit() runs in the task
void afrx_ptt(bool on);
bool afrx_ptt_held(void);        // for transmit(): go on while true
bool afrx_transmitting(void);    // the PTT held or the transmission still ending
void afrx_data(void);            // the receiver's data() to run in the task (as a transmission: the recording off)
// For the receiver (its task): the time (systime_get_us()) a sample ended, at: its index since rx_init(), Q4, its low
// 32 bits (they wrap every 3.9 h at 19.2 kHz), within half that either side of the newest sample; false: not known yet
// (with precise_clock only: some halves timed first; within some us)
bool afrx_sample_us(uint32_t at, uint32_t *us);

// For the transmit() of the receivers that send 4FSK through the physical layer's FIFO (NXDN, M17): the mic on, the
// FIFO emptied, the modem's level scaled (MODEM_MOD_SCALE_ONE: as calibrated) ...
void afrx_fifo_prepare(uint32_t mod_scale);
// ... then, the first symbols put, the transmitter keyed (false: it could not be) ...
bool afrx_fifo_key(bool low_power);
bool afrx_fifo_key_at(bool low_power, uint32_t at); // the modem's send timing from systime_get_us() at (p25_phy.h)
// ... and at the end the last block sent, the transmitter off, the level and the mic as before; returns the FIFO's
// underruns (keyed false: only the level and the mic)
uint32_t afrx_fifo_finish(bool keyed);

#endif
