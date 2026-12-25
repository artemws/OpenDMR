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

// APRS packets (APRS 1.0.1) in a received AX.25 UI frame: who sent it, the position (uncompressed, compressed, Mic-E)
// and its text (the comment, a status, a message). No OS, no hardware; also built on the PC (tools/aprs/c).
#ifndef APRS_PARSE_H
#define APRS_PARSE_H

#include <stdbool.h>
#include <stdint.h>

#define APRS_CALL_MAX 10 // "BG8AM-15" and its 0
#define APRS_TEXT_MAX 48 // the text kept (UTF-8, cut on a character), and its 0

typedef struct {
    char call[APRS_CALL_MAX];
    bool has_position;
    int32_t lat_e6;  // micro degrees, north +
    int32_t lon_e6;  // east +
    char symbol[2];  // the symbol table and code ('/', '>': a car)
    char text[APRS_TEXT_MAX];
} aprs_packet_t;

// false: not an APRS packet of a kind kept (an object, an item, a third-party packet, telemetry ...), or broken
bool aprs_parse(const uint8_t *frame, int length, aprs_packet_t *out);

// An APRS message (APRS 1.0.1 chapter 14, ":ADDRESSEE:text{id"), its acknowledgement (":ADDRESSEE:ackid") or
// rejection ("rejid"). The reply-ack form ("{MM}AA", aprs.org/aprs11/replyacks.txt) gives the id MM. Telemetry
// definitions (PARM. UNIT. EQNS. BITS.) are not messages
#define APRS_MESSAGE_TEXT_MAX 68 // 67 octets and its 0
#define APRS_MESSAGE_ID_MAX   6  // 5 characters and its 0

enum { APRS_MESSAGE_TEXT = 0, APRS_MESSAGE_ACK = 1, APRS_MESSAGE_REJ = 2 };

typedef struct {
    char from[APRS_CALL_MAX];
    char to[APRS_CALL_MAX];          // the addressee, its padding spaces left out
    uint8_t kind;                    // APRS_MESSAGE_xxx
    char id[APRS_MESSAGE_ID_MAX];    // "": none (a text that wants no acknowledgement)
    char text[APRS_MESSAGE_TEXT_MAX]; // UTF-8 as sent (APRS says ASCII; some send UTF-8)
} aprs_message_t;

// false: not a message (or a telemetry definition, or broken)
bool aprs_parse_message(const uint8_t *frame, int length, aprs_message_t *out);

#endif
