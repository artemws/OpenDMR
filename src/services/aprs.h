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

#ifndef DM32_APRS_H
#define DM32_APRS_H

#include <stdbool.h>
#include <stdint.h>
#include "codeplug.h"
#include "radio.h"

// APRS position beacons (aprs.c, from the main firmware's functions/aprs.c): the AX.25 UI frame of the channel's APRS
// configuration (CPS), its position from the GPS or fixed, sent as AFSK by the radio task. The mode is the APRS
// options': off, manual (SK1 + 3), PTT (after a transmission on the channel), auto (each interval, decaying when not
// moving) or smart beaconing (by the speed and the turns). FM channels with an APRS configuration only.

// The smart beaconing ranges (the APRS options' limits; aprs.c keeps the settings within them: a field never set is 0,
// and a slow rate of 0 beaconed every second, #497)
#define APRS_SMART_SLOW_RATE_MIN  1 // min
#define APRS_SMART_SLOW_RATE_MAX  100
#define APRS_SMART_FAST_RATE_MIN  10 // s
#define APRS_SMART_FAST_RATE_MAX  180
#define APRS_SMART_LOW_SPEED_MIN  2 // km/h
#define APRS_SMART_LOW_SPEED_MAX  30
#define APRS_SMART_HIGH_SPEED_MIN 2
#define APRS_SMART_HIGH_SPEED_MAX 90
#define APRS_SMART_TURN_ANGLE_MIN 5 // degrees
#define APRS_SMART_TURN_ANGLE_MAX 90
#define APRS_SMART_TURN_SLOPE_MIN 1 // 10 degrees / speed
#define APRS_SMART_TURN_SLOPE_MAX 255
#define APRS_SMART_TURN_TIME_MIN  5 // s
#define APRS_SMART_TURN_TIME_MAX  180

void aprs_tick(void);   // the input task, each pass
bool aprs_is_active(void); // beaconing on (SK1 + 1), not suspended
bool aprs_channel_has_config(void); // the selected channel names an APRS configuration (it opts in)
void aprs_toggle(void); // SK1 + 1: beaconing on / off (aprsBeaconingToggles())
uint16_t aprs_test_frame(int flags, const uint8_t **frame); // a test frame (cli) after flags flags, its bits
void aprs_send(void);   // SK1 + 3 or the menu's "send now": a beacon now, in any mode but OFF
void aprs_after_ptt(void); // a transmission of the PTT ended (the PTT mode)
// The satellite screen (#55), as OpenGD77: a beacon now through the satellite's digipeater, with the APRS
// configuration named as the satellite (its path: RS0ISS for the ISS ...), on the channel the screen tuned (the
// satellite's APRS uplink, Doppler corrected); in any beaconing mode. An error tone when there is no configuration of
// that name, no position, or the radio refused it
void aprs_send_satellite(const char *name);
// The APRS configuration named name (as the satellite screen names them): its index 1 .., 0 none; *config filled
int aprs_config_find(const char *name, codeplug_aprs_config_t *config);
// call ("BG8AM-9") is the one this radio's beacons go out with (its name, the configuration's SSID)
bool aprs_is_own(const char *call);
// The frequency a configuration's beacons go on (10 Hz), 0: the channel's own
uint32_t aprs_config_frequency(const codeplug_aprs_config_t *c);
bool aprs_is_sending(void);

// Messages (#663): on the selected FM channel when its APRS configuration beacons there (no frequency of its own, or
// the channel's): where the APRS receiver runs (radio_rx.c), so an answer is heard. The message's frame (APRS 1.0.1
// chapter 14: ":ADDRESSEE:text{id") from the radio's name and the configuration's SSID, along its path, on the
// channel; to: "BG8AM-9" (up to 9 characters), text: up to 67 octets ('|' '~' '{' sent as spaces), id: "" for none
// (an acknowledgement's text "ack12"). The radio request (radio_result()), 0: not taken (no such channel, no
// callsign, the radio busy or another frame with it)
bool aprs_message_channel(void);
radio_request_t aprs_send_message(const char *to, const char *text, const char *id); // a beacon asked or with the radio task (the satellite screen doesn't retune meanwhile)

// The cable command line (app/cli.c) reports why a manual beacon was or was not sent. Bits of flags: 0 enabled,
// 1 the channel has an APRS configuration, 2 a usable position, 3 an LRRP is with the DMR engine, 4 it was queued,
// 5..7 the beaconing mode, 8 a YSF position burst is with the YSF receiver, 9 it went out. The position is in 1E-7
// degrees, 0 when unknown.
void aprs_debug_status(uint32_t *flags, int32_t *lat_e7, int32_t *lon_e7);

#endif
