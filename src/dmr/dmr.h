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

#ifndef DM32_DMR_H
#define DM32_DMR_H

#include <stdbool.h>
#include <stdint.h>
#include "codeplug.h"
#include "dmr_data.h"

// DMR (dmr.c): the main firmware's HR_C7000 engine (hr_c7000.c) behind the radio service. The radio service tunes the
// FD6818 and calls these; the UI reads the call.

void dmr_init(void);  // the engine's state and its interrupts (vectors 61 - 64)
void dmr_start(void); // its task

void dmr_enter(const codeplug_channel_t *channel);   // from FM: the modem to DMR, then dmr_channel()
void dmr_retune(void);                               // DMR to DMR: the engine stopped before the FD6818 is tuned again
void dmr_channel(const codeplug_channel_t *channel); // then the engine on that channel (colour code, timeslot ...)
void dmr_leave(void);                                // to FM
void dmr_modem_calibration(void);                    // the modem's DMR calibration (transmitting)

void dmr_transmit(bool on);     // the PTT: the engine wakes the repeater if needed and transmits; off: it ends
#define DMR_DEFAULT_TG 9 // a DMR channel or VFO without a contact or RX group transmits to it
// the TG, or TX_TARGET_PC_FLAG << 24 | the called ID (tx_target.c); 0: none (no contact, no RX group): transmits to
// DMR_DEFAULT_TG and the TG and RX group filters let all calls through (#455)
void dmr_set_tx_id(uint32_t id);
void dmr_set_own_id(uint32_t id); // the DMR ID changed (number entry)
bool dmr_is_transmitting(void); // asked or still ending
bool dmr_has_sync(void);        // a DMR signal's timeslots found (scan; kept after the signal)
bool dmr_channel_busy(void);    // a DMR call on the channel now (its timeslots followed)
bool dmr_repeater_failed(void);   // the repeater didn't wake up
bool dmr_repeater_mode(void);     // the channel transmits to a repeater (RMO: RX and TX apart, not forced DMO)
void dmr_repeater_answer_beep(bool on); // repeater mode: the start beep once it answers (before the PTT)

// APRS over DMR: one LRRP position report to a gateway, reusing the current DMR channel. Coordinates are 1e-7 degrees.
// A data transmission (dmr_data.h: APRS, text messages): queued for the radio's next chance (repeater mode: woken
// first); its state then busy, failed (wake failure, engine reset, cancelled)
bool dmr_data_send(const dmr_data_tx_t *tx);
bool dmr_data_busy(void);
bool dmr_data_failed(void);
void dmr_data_cancel(void);
bool dmr_aprs_send_position(int32_t latitude_e7, int32_t longitude_e7, uint16_t speed_knots, uint16_t course,
                            uint32_t destination, uint32_t source);
bool dmr_aprs_busy(void);   // a queued report is still being transmitted
bool dmr_aprs_failed(void); // it ended without transmitting (wake failure, engine reset, radio task abort)
void dmr_aprs_cancel(void); // drop it and leave the engine in receive

typedef struct {
    uint32_t source;   // the caller's DMR ID
    uint32_t tg_or_pc; // the talk group, or LAST_HEARD_PC_FLAG << 24 | the called ID (last_heard.h)
    uint8_t timeslot;  // 0: TS1, 1: TS2
    uint8_t cc;        // the colour code the call came on (with the CC filter off: any)
    bool has_location; // a GPS Info LC was heard from this caller (position.h)
    int32_t latitude_e5;  // 1/100000 degree, + north
    int32_t longitude_e5; // 1/100000 degree, + east
} dmr_call_t;

bool dmr_call(dmr_call_t *call); // a call is shown (the caller known); false: none

// The DMR filter settings for a call to tg_or_pc (the TG, or PC_CALL_FLAG << 24 | the called ID) from source
bool dmr_tg_filter(uint32_t tg_or_pc, uint32_t source);
// The software receiver (dmr_soft.c): the engine transmits for it; the calls it receives shown as the engine's
void dmr_engine_resume(void); // its receive state from scratch, before it transmits
void dmr_engine_transmit(bool on);
bool dmr_engine_transmitting(void);
void dmr_lc_heard(const uint8_t lc[9], uint8_t timeslot, uint8_t cc); // a Full LC heard (9 bytes) on timeslot 0 / 1
void dmr_call_over(void);                                 // the call heard ended
// A position from a data packet (dmr_soft.c: an LRRP report) from source to destination (a talk group when group),
// on timeslot 0 / 1: to Last heard if the receive filters take it, as a text message
void dmr_location_heard(uint32_t source, uint32_t destination, bool group, uint8_t timeslot, int32_t latitude_e5,
                        int32_t longitude_e5);
void dmr_soft_call_beeps(bool begin); // the software receiver's call began / ended: the receive beeps (dmr.c)
void dmr_soft_tick(void);             // the engine's task while the software receiver runs: those beeps played

#endif
