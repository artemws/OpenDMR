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
 * OpenDMR: MDC1200 and DTMF received on FM (#472): the caller's unit ID (a PTT ID, an emergency, ...), or the DTMF
 * symbols sent, shown as the digital modes' callers are, and in the last heard list. The radio task polls (squelch_check()), the screens read
 * mdc_rx_call().
 */

#ifndef DM32_MDC_RX_H
#define DM32_MDC_RX_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint8_t op;
    uint8_t arg;
    uint16_t unit_id;
} mdc_rx_call_t;

void mdc_rx_arm(bool fm);           // receive_on(): the FFSK receiver on an FM channel, off on any other
void mdc_rx_pass(bool has_carrier); // each pass of the squelch on FM: a packet read, the call shown or gone
bool mdc_rx_call(mdc_rx_call_t *out); // the caller to show now (false: none)
// DTMF received on FM: the symbols of the carrier ('0' - '9', 'A' - 'D', '*', '#'; the last MDC_RX_DTMF_MAX), shown as
// an MDC1200 caller is (false: none now)
#define MDC_RX_DTMF_MAX 20
typedef struct {
    char symbols[MDC_RX_DTMF_MAX + 1];
} mdc_rx_dtmf_t;
bool mdc_rx_dtmf(mdc_rx_dtmf_t *out);

// The unit ID as shown: a private contact's name with that number (the 4 hex digits read as a decimal number), else
// the 4 hex digits
void mdc_rx_caller_text(uint16_t unit_id, char *out, int size);

#endif
