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

#ifndef DM32_TETRA_RADIO_H
#define DM32_TETRA_RADIO_H

#include <stdbool.h>
#include <stdint.h>

#include "tetra_mac.h"
#include "tetra_phy.h"

// TETRA downlink receive (#669): the discriminator recorded at 38.4 kHz with the FD6818's widest filters
// (trx_wide_baseband()), the receiver tetra_phy.c on it: the cell's SYNC and SYSINFO. Its state in the overlay RAM
// (OVERLAY_TETRA). Started by radio_rx.c on a TETRA channel or VFO (CODEPLUG_MODE_TETRA, receive only); a new SYNC or
// SYSINFO, a lock found or lost, a call's change: the screens told (UI_DATA_SIGNAL).
// The calls on the cell followed from its signalling (tetra_mac.c); with the voice on (tetra_radio_set_voice(), off at
// power on and never saved) the speech of a call on this carrier played (tetra_codec.c), unless the call or the cell
// is encrypted: encrypted speech is never decoded.

typedef struct {
    bool locked;       // the cell's bursts followed
    tetra_cell cell;   // as last decoded (sync_valid, sysinfo_valid: anything yet)
    tetra_stats stats;
    uint8_t tn, fn, mn; // the next burst's timeslot (0 .. 3), frame, multiframe
    tetra_call_t call; // the call followed (call.active)
    bool aie;          // the cell offers air interface encryption
    bool playing;      // the call's speech played
    uint32_t seq;      // counts the changes (the screen redraws on a new one)
} tetra_result_t;

typedef struct {
    uint32_t halves, missed, busy_us_max, busy_us_sum; // afrx (the CPU: busy_us_sum / halves of 6.67 ms)
    uint32_t calls_played, frames, frames_lost, pcm_drops, underruns, decode_us_max, decode_us_sum; // the speech
} tetra_radio_stats_t;
extern volatile tetra_radio_stats_t tetra_radio_stats;
extern volatile tetra_result_t tetra_radio_view; // the result (over the cable too)
// Test (over the cable): inject_n samples (int16) at inject_at, round and round, instead of the recording's; 0: off.
// The overlay RAM above the receiver's (ckcpu.ld __tetra_ram_end) is free while it runs
extern volatile uint32_t tetra_radio_inject_at, tetra_radio_inject_n;

void tetra_radio_start(void);
void tetra_radio_stop(void);
void tetra_radio_result(tetra_result_t *out);
// The voice: a call's speech played (not saved: off at power on)
void tetra_radio_set_voice(bool on);
bool tetra_radio_voice(void);
// The cell the receiver follows (it runs, is locked and has decoded a SYNC): its result; false: none
bool tetra_radio_cell(tetra_result_t *out);

#endif
