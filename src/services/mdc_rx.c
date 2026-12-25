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
 * OpenDMR: MDC1200 and DTMF received on FM (#472, mdc_rx.h).
 *
 * A caller is shown from its packet till the carrier closes, and MDC_HOLD_MS after (a PTT ID sent at the end, as most
 * radios do, comes just before the carrier goes). A new carrier without a packet takes it away. DTMF the same: the
 * symbols of a carrier in a row (an ANI, a code typed), into the last heard list when the carrier closes.
 */

#include <stdio.h>
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "trx.h"
#include "systime.h"
#include "mdc1200.h"
#include "codeplug.h"
#include "dmr_ids.h"
#include "last_heard.h"
#include "radio_internal.h"
#include "mdc_rx.h"

#define MDC_HOLD_MS 5000

static bool armed = false;
static bool heard = false;      // a packet in this carrier (or after it closed)
static bool carrier = false;    // the carrier as the last pass saw it
static uint32_t hold_from = 0;  // the carrier closed then (or the packet came then, with no carrier)
static mdc_rx_call_t last;
static bool shown = false;      // as last told to the screens
static char dtmf[MDC_RX_DTMF_MAX + 1]; // the DTMF symbols of this carrier (or of the one that closed)
static uint8_t dtmf_count = 0;
static bool dtmf_listed = false;       // in the last heard list (its carrier closed)

void mdc_rx_arm(bool fm)
{
    trx_fsk_rx(MDC1200_RX_SYNC, MDC1200_CODED_SIZE, fm);
    taskENTER_CRITICAL();
    armed = fm;
    if (!fm) {
        heard = false;
        dtmf_count = 0;
    }
    taskEXIT_CRITICAL();
}

static bool held(uint32_t now)
{
    return carrier || ((now - hold_from) < MDC_HOLD_MS);
}

static bool showing(uint32_t now)
{
    return heard && held(now);
}

static bool dtmf_showing(uint32_t now)
{
    return (dtmf_count > 0) && held(now);
}

// A DTMF symbol: after the others of the carrier (the oldest dropped when full)
static void heard_dtmf(char symbol, uint32_t now)
{
    taskENTER_CRITICAL();
    if (dtmf_count == MDC_RX_DTMF_MAX) {
        memmove(dtmf, &dtmf[1], MDC_RX_DTMF_MAX - 1);
        dtmf_count--;
    }
    dtmf[dtmf_count++] = symbol;
    dtmf[dtmf_count] = '\0';
    dtmf_listed = false;
    if (!carrier) {
        hold_from = now;
    }
    taskEXIT_CRITICAL();
}

void mdc_rx_caller_text(uint16_t unit_id, char *out, int size)
{
    uint32_t number = 0;
    bool decimal = true;

    for (int shift = 12; shift >= 0; shift -= 4) {
        uint8_t digit = (uint8_t)((unit_id >> shift) & 0x0F);

        decimal = decimal && (digit <= 9);
        number = (number * 10) + digit;
    }
    if (!decimal || (number == 0) || !dmr_ids_contact_name(number, out, (size_t)size)) {
        snprintf(out, (size_t)size, "%04X", unit_id);
    }
}

static void heard_packet(const mdc1200_packet_t *packet, uint32_t now)
{
    char caller[LAST_HEARD_TEXT_SIZE];
    char name[CODEPLUG_NAME_LENGTH + 1];

    taskENTER_CRITICAL();
    last.op = packet->op;
    last.arg = packet->arg;
    last.unit_id = packet->unit_id;
    heard = true;
    if (!carrier) {
        hold_from = now;
    }
    taskEXIT_CRITICAL();

    // the list: "1234", or "1234 name" with a contact's (the digital modes' "callsign name")
    mdc_rx_caller_text(packet->unit_id, name, sizeof(name));
    snprintf(caller, sizeof(caller), "%04X", packet->unit_id);
    if (strcmp(name, caller) != 0) {
        snprintf(caller, sizeof(caller), "%04X %s", packet->unit_id, name);
    }
    last_heard_add_callsign(LAST_HEARD_TS_MDC, caller, "MDC1200");
}

// The packet as it came, else inverted (the chip finds the sync in either polarity and gives the bytes as they came)
static bool decode(uint8_t coded[MDC1200_CODED_SIZE], mdc1200_packet_t *packet)
{
    if (mdc1200_decode(coded, packet)) {
        return true;
    }
    for (int i = 0; i < MDC1200_CODED_SIZE; i++) {
        coded[i] = (uint8_t)~coded[i];
    }
    return mdc1200_decode(coded, packet);
}

void mdc_rx_pass(bool has_carrier)
{
    uint8_t coded[MDC1200_CODED_SIZE];
    mdc1200_packet_t packet;
    uint32_t now = systime_get_ms();
    bool now_shown;

    if (!armed) {
        return;
    }
    char symbol = 0;
    uint8_t got;

    taskENTER_CRITICAL();
    if (has_carrier && !carrier) {
        heard = false; // another transmission: not the last caller's
        dtmf_count = 0;
    } else if (!has_carrier && carrier) {
        hold_from = now;
    }
    carrier = has_carrier;
    taskEXIT_CRITICAL();

    got = trx_fsk_rx_poll(coded, sizeof(coded), &symbol);
    if ((got & TRX_RX_PACKET) && decode(coded, &packet)) {
        heard_packet(&packet, now);
    }
    if (got & TRX_RX_DTMF) {
        heard_dtmf(symbol, now);
    }
    if (!has_carrier && (dtmf_count > 0) && !dtmf_listed) { // the carrier closed: the symbols into the list
        dtmf_listed = true;
        last_heard_add_callsign(LAST_HEARD_TS_MDC, dtmf, "DTMF");
    }
    now_shown = showing(now) || dtmf_showing(now);
    if (now_shown != shown) {
        shown = now_shown;
        post_signal();
    }
}

bool mdc_rx_dtmf(mdc_rx_dtmf_t *out)
{
    bool show;

    taskENTER_CRITICAL();
    show = armed && dtmf_showing(systime_get_ms());
    memcpy(out->symbols, dtmf, sizeof(out->symbols));
    taskEXIT_CRITICAL();
    return show;
}

bool mdc_rx_call(mdc_rx_call_t *out)
{
    bool show;

    taskENTER_CRITICAL();
    show = armed && showing(systime_get_ms());
    *out = last;
    taskEXIT_CRITICAL();
    return show;
}
