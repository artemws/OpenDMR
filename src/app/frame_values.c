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
 * OpenDMR: the live values the screens draw from, once per frame (frame_values.h).
 */

#include "radio.h"
#include "systime.h"
#include "ui.h"
#include "frame_values.h"

static uint32_t call_started_ms; // when a call was first shown (frame_call_seconds())

// A value of type T read from live(&value) once per frame (ui_frame()), its result kept with it; a call found after
// none: its time starts
#define FRAME_CALL(name, type, live)                                                                                   \
    bool name(type *out)                                                                                               \
    {                                                                                                                  \
        static uint32_t frame = 0;                                                                                     \
        static bool read = false;                                                                                      \
        static bool found;                                                                                             \
        static type value;                                                                                             \
                                                                                                                       \
        if (!read || (frame != ui_frame())) {                                                                          \
            bool was = read && found;                                                                                  \
                                                                                                                       \
            found = live(&value);                                                                                      \
            frame = ui_frame();                                                                                        \
            read = true;                                                                                               \
            if (found && !was) {                                                                                       \
                call_started_ms = ui_frame_ms(); /* the frame's time (frame_call_seconds()) */                         \
            }                                                                                                          \
        }                                                                                                              \
        *out = value;                                                                                                  \
        return found;                                                                                                  \
    }

FRAME_CALL(frame_dmr_call, dmr_call_t, dmr_call)
FRAME_CALL(frame_p25_call, p25_call_t, p25_radio_call)
FRAME_CALL(frame_nxdn_call, nxdn_call_t, nxdn_radio_call)
FRAME_CALL(frame_m17_call, m17_call_t, m17_radio_call)
FRAME_CALL(frame_ysf_call, ysf_call_t, ysf_radio_call)
FRAME_CALL(frame_dstar_call, dstar_call_t, dstar_radio_call)
FRAME_CALL(frame_mdc_call, mdc_rx_call_t, mdc_rx_call)
FRAME_CALL(frame_dtmf, mdc_rx_dtmf_t, mdc_rx_dtmf)
FRAME_CALL(frame_tetra_cell, tetra_result_t, tetra_radio_cell)

int frame_signal_dbm(void)
{
    static uint32_t frame = 0;
    static bool read = false;
    static int value;

    if (!read || (frame != ui_frame())) {
        value = radio_signal_dbm();
        frame = ui_frame();
        read = true;
    }
    return value;
}

uint32_t frame_call_seconds(void)
{
    static uint32_t frame = 0;
    static uint32_t seconds;

    if (frame != ui_frame()) {
        frame = ui_frame();
        seconds = (ui_frame_ms() - call_started_ms) / 1000;
    }
    return seconds;
}

bool frame_receiving(void)
{
    static uint32_t frame = 0;
    static bool read = false;
    static bool value;

    if (!read || (frame != ui_frame())) {
        value = radio_is_receiving();
        frame = ui_frame();
        read = true;
    }
    return value;
}
