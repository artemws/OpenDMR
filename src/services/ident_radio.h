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

#ifndef DM32_IDENT_RADIO_H
#define DM32_IDENT_RADIO_H

#include <stdbool.h>
#include <stdint.h>

// Which digital mode is on the channel (#573): the discriminator recorded as for the software receivers, and the
// demodulators of all the modes on the same samples, each with its own sync hunt (dmr_demod, p25_demod for P25 and
// YSF: their receive filter shared; m17_demod_fast, dstar_demod, nxdn_core at both rates). No vocoder: the state in
// the overlay RAM (OVERLAY_IDENT). Started by radio_rx.c on a channel marked CODEPLUG_IDENTIFY (ident_screen.c), never transmits.

typedef enum {
    IDENT_NONE = 0,
    IDENT_DMR,
    IDENT_P25,
    IDENT_YSF,
    IDENT_NXDN48,
    IDENT_NXDN96,
    IDENT_DSTAR,
    IDENT_M17,
} ident_mode_t;

typedef struct {
    uint8_t mode;     // ident_mode_t
    int16_t value;    // DMR colour code, P25 NAC, NXDN RAN, YSF DG-ID, M17 CAN; -1: not known
    uint8_t timeslot; // DMR: 1 or 2 of the burst that gave the colour code; 0: not known
    bool encrypted;   // DMR: the EMB's PI; P25: an ALGID that isn't clear
    uint32_t seq;     // counts the changes (the screen redraws on a new one)
} ident_result_t;

typedef struct {
    uint32_t halves, missed, busy_us_max, busy_us_sum; // afrx (the CPU: busy_us_sum / halves of 6.67 ms)
    uint32_t switches;                                 // the two groups of demodulators taken in turn
} ident_radio_stats_t;
extern volatile ident_radio_stats_t ident_radio_stats;
extern volatile uint32_t ident_all_at_once; // test (over the cable): all the demodulators together, no turns

void ident_radio_start(void);
void ident_radio_stop(void);
void ident_radio_result(ident_result_t *out); // mode IDENT_NONE: nothing found yet

#endif
