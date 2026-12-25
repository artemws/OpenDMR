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

#ifndef DM32_FRAME_VALUES_H
#define DM32_FRAME_VALUES_H

// The live values the screens draw from (the signal, the call shown), read once per frame: the UI draws the screen
// once per strip of the display (ui.c, framebuffer.h), and a value that changed between two strips would show half
// old, half new (the S meter crosses a strip's edge, a call starting mid frame gave half a call panel). The first read
// in a frame takes the live value, the others that frame get the same.

#include <stdbool.h>
#include "dmr.h"
#include "p25_radio.h"
#include "nxdn_radio.h"
#include "m17_radio.h"
#include "ysf_radio.h"
#include "dstar_radio.h"
#include "mdc_rx.h"
#include "tetra_radio.h"

int frame_signal_dbm(void); // radio_signal_dbm()
bool frame_receiving(void); // radio_is_receiving()
bool frame_dmr_call(dmr_call_t *out);
bool frame_p25_call(p25_call_t *out);
bool frame_nxdn_call(nxdn_call_t *out);
bool frame_m17_call(m17_call_t *out);
bool frame_ysf_call(ysf_call_t *out);
bool frame_dstar_call(dstar_call_t *out);
bool frame_mdc_call(mdc_rx_call_t *out); // an MDC1200 caller on FM (#472)
bool frame_dtmf(mdc_rx_dtmf_t *out);      // DTMF symbols received on FM
bool frame_tetra_cell(tetra_result_t *out); // the TETRA cell followed (tetra_radio_cell())
// Seconds since the call shown was found (by one of the above, after none): the call panel's time
uint32_t frame_call_seconds(void);

#endif
