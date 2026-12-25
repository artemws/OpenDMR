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

// The APRS receiver (#366): the FM discriminator recorded as the software receivers do (afrx.c), the AFSK 1200
// packets in it decoded. Its state lives in the overlay RAM (OVERLAY_APRS: no code there, ckcpu.ld .aprs_rx).
// Prototype: the frames decoded go into a ring for tools over the cable (tools/aprs/afsk_heard.py), the recording
// can be kept too (tools/aprs/afsk_capture.py).
#ifndef APRS_RADIO_H
#define APRS_RADIO_H

#include <stdbool.h>
#include <stdint.h>

#include "aprs_demod.h"

#define APRS_RADIO_TAP 20000 // 2.5 s at 8 kHz
#define APRS_RADIO_HEARD 4   // the last frames decoded

// Over the cable: aprs_radio_tap_arm set to 1, the next samples go into aprs_radio_tap (aprs_radio_tap_n samples in
// so far) until it is full, then it is 0 again.
extern int16_t aprs_radio_tap[APRS_RADIO_TAP];
extern volatile uint32_t aprs_radio_tap_n;
extern volatile uint32_t aprs_radio_tap_arm;

// The last frames decoded (no FCS): frame k (counted from 1) in aprs_radio_heard[(k - 1) % APRS_RADIO_HEARD], its
// length beside it; aprs_radio_heard_n the frames so far (since the start)
extern uint8_t aprs_radio_heard[APRS_RADIO_HEARD][APRS_DEMOD_FRAME_MAX];
extern volatile uint16_t aprs_radio_heard_len[APRS_RADIO_HEARD];
extern volatile uint32_t aprs_radio_heard_n;

typedef struct {
    uint32_t halves;
    uint32_t missed_halves;
    uint32_t busy_max_us;
    uint32_t crc_errors; // the demodulator's: frames whose FCS was wrong (one per slicer)
} aprs_radio_stats_t;
extern volatile aprs_radio_stats_t aprs_radio_stats;

// The radio task (radio_rx.c aprs_rx_update()); false: the recording is busy. speaker: the FM played from here
// (aprs_radio_denoise: the whine out; or the bass and treble set, #580). frames: the APRS frames looked for (not on an
// FM channel running only for the bass and treble)
bool aprs_radio_start(bool speaker, bool frames);
void aprs_radio_decode(bool frames); // the same while running
void aprs_radio_stop(void);
// The speaker's FM played from here or not (the broadcast receiver has the speaker); off: returns with the audio path
// back. Only while running with aprs_radio_denoise or the bass and treble
void aprs_radio_play(bool on);
bool aprs_radio_playing(void); // the speaker's FM from here: the modem's own FM audio left off
bool aprs_radio_denoise_wanted(void);  // the option (Sound options' APRS denoise)
bool aprs_radio_denoise_changed(void); // running with the option, bass and treble as they were: restart

#endif
