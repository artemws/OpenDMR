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

// The TETRA receiver on the radio (#669, tetra_radio.h): afrx's recording at 38.4 kHz, as it comes, into tetra_phy.c;
// its signalling into tetra_mac.c (the calls), a call's speech into tetra_codec.c and the playback (voice_play.c) when
// the voice is on; what it decoded copied out every few ms for the screen and the cable.

#include <stddef.h>
#include <string.h>

#include "FreeRTOS.h"
#include "task.h"
#include "vocoder.h"
#include "afrx.h"
#include "p25_phy.h"
#include "trx.h"
#include "systime.h"
#include "ui.h"
#include "tetra_codec.h"
#include "tetra_mac.h"
#include "voice_play.h"
#include "tetra_radio.h"

#define TETRA_BSS __attribute__((section(".tetra_bss"))) // the overlay RAM (ckcpu.ld .tetra_rx), not zeroed

volatile tetra_radio_stats_t tetra_radio_stats;
volatile tetra_result_t tetra_radio_view;
volatile uint32_t tetra_radio_inject_at, tetra_radio_inject_n;

#define CALL_TIMEOUT 100 // bursts (1.4 s): a call not heard for so long over
#define PCM_FRAMES   16  // 480 ms of decoded speech
#define PLAY_START   3   // frames queued before the playback starts (two every 56.7 ms, none in frame 18)
#define PLAY_START_MS 60

static volatile bool voice_on; // not saved: off at power on (the UI task writes, the receiver reads)

static tetra_phy phy TETRA_BSS;
static tetra_mac mac TETRA_BSS;
static tetra_acelp_t acelp TETRA_BSS;
static int16_t pcm[PCM_FRAMES][TETRA_SPEECH_SAMPLES] TETRA_BSS;
static uint32_t inject_pos TETRA_BSS;
static bool playing TETRA_BSS; // the playback prepared for the call

void tetra_radio_set_voice(bool on)
{
    voice_on = on;
}

bool tetra_radio_voice(void)
{
    return voice_on;
}

static void on_signal(void *ctx, const uint8_t *b, int n, uint8_t tn)
{
    (void)ctx;
    tetra_mac_block(&mac, b, n, tn, phy.clock);
}

static void on_speech(void *ctx, uint8_t tn, const uint8_t *a, const uint8_t *b, bool good)
{
    (void)ctx;
    if (good) {
        tetra_mac_speech(&mac, tn, a, phy.clock);
    }
    if (!playing || !(mac.call.tn_mask & (1u << tn))) {
        return;
    }
    uint32_t t0 = systime_get_us();
    for (int k = 0; k < 2; k++) {
        int16_t *out = voice_play_frame();
        if (!out) { // the playback fell behind: the newest frame dropped
            tetra_radio_stats.pcm_drops++;
            continue;
        }
        tetra_acelp_decode(&acelp, k ? b : a, !good, out); // a lost one: concealed
        voice_play_put();
        tetra_radio_stats.frames++;
        if (!good) {
            tetra_radio_stats.frames_lost++;
        }
    }
    uint32_t us = systime_get_us() - t0;
    tetra_radio_stats.decode_us_sum += us;
    if (us > tetra_radio_stats.decode_us_max) {
        tetra_radio_stats.decode_us_max = us;
    }
}

static void rx_init(void)
{
    tetra_phy_init(&phy);
    tetra_mac_init(&mac);
    tetra_acelp_init(&acelp);
    phy.on_signal = on_signal;
    phy.on_speech = on_speech;
    phy.ctx = NULL;
    inject_pos = 0;
    playing = false;
}

// after each chunk: the cell to the MAC, the call's timeslots to the receiver, the playback with the call
static void follow_call(void)
{
    if (phy.cell.sysinfo_valid) {
        tetra_mac_cell(&mac, phy.cell.main_carrier, phy.cell.bs_service);
    }
    tetra_mac_tick(&mac, phy.clock, CALL_TIMEOUT);
    phy.speech_mask = tetra_mac_traffic_mask(&mac, phy.fn);
    phy.signal_mask = tetra_mac_signal_mask(&mac);
    phy.speech_first = mac.call.active && mac.call.setup_seen;
    bool want = voice_on && tetra_mac_call_clear(&mac);
    if (want && !playing) {
        tetra_acelp_init(&acelp);
        voice_play_prepare();
        tetra_radio_stats.calls_played++;
    } else if (!want && playing) {
        voice_play_end(); // what is queued played out, then the speaker off
    }
    playing = want;
}

static void samples(int16_t *x, int n)
{
    uint32_t inject_n = tetra_radio_inject_n;
    if (inject_n) {
        const int16_t *in = (const int16_t *)tetra_radio_inject_at;
        for (int i = 0; i < n; i++) {
            x[i] = in[inject_pos];
            inject_pos = (inject_pos + 1 < inject_n) ? inject_pos + 1 : 0;
        }
    }
    tetra_phy_samples(&phy, x, n);
    follow_call();
}

// every few ms: the result copied out of the overlay
static void poll(void)
{
    tetra_result_t r;
    r.locked = phy.locked;
    r.cell = phy.cell;
    r.stats = phy.stats;
    r.tn = phy.tn;
    r.fn = phy.fn;
    r.mn = phy.mn;
    r.call = mac.call;
    r.aie = mac.aie_known && mac.aie;
    r.playing = playing;
    taskENTER_CRITICAL();
    r.seq = tetra_radio_view.seq;
    if ((r.stats.sync_ok != tetra_radio_view.stats.sync_ok) ||
        (r.stats.sysinfo_ok != tetra_radio_view.stats.sysinfo_ok) || (r.locked != tetra_radio_view.locked) ||
        memcmp(&r.call, (const void *)&tetra_radio_view.call, offsetof(tetra_call_t, last_heard)) ||
        (r.playing != tetra_radio_view.playing)) {
        r.seq++;
    }
    bool changed = (r.seq != tetra_radio_view.seq);
    memcpy((void *)&tetra_radio_view, &r, sizeof(r));
    taskEXIT_CRITICAL();
    if (changed) {
        ui_event_t ev = {.type = UI_EVENT_DATA, .what = UI_DATA_SIGNAL};

        ui_post(&ev); // the screens redraw the cell
    }
}

// the recording's samples until the task reads them (p25_phy.c afrec_ring(): the 1 ms tick writes); 53 ms
#define REC_RING 2048
static int16_t rec_ring[REC_RING] TETRA_BSS;

static const voice_play_cfg_t play_cfg = {
    .frames = &pcm[0][0],
    .count = PCM_FRAMES,
    .frame_samples = TETRA_SPEECH_SAMPLES,
    .start = PLAY_START,
    .start_ms = PLAY_START_MS,
    .underruns = &tetra_radio_stats.underruns,
    .agc = true,
};

static const afrx_ops_t ops = {
    .bw = AFREC_BW_FLAT, // no band-pass, no de-emphasis
    .rate = AFREC_38K4,  // the recording as it comes
    .ring = rec_ring,
    .ring_n = REC_RING,
    .overlay = OVERLAY_TETRA,
    .rx_init = rx_init,
    .samples = samples,
    .poll = poll,
    .play = &play_cfg,
    .stats = {
        .halves = &tetra_radio_stats.halves,
        .missed = &tetra_radio_stats.missed,
        .busy_us_max = &tetra_radio_stats.busy_us_max,
        .busy_us_sum = &tetra_radio_stats.busy_us_sum,
    },
};

void tetra_radio_start(void)
{
    taskENTER_CRITICAL();
    memset((void *)&tetra_radio_view, 0, sizeof(tetra_radio_view));
    taskEXIT_CRITICAL();
    trx_wide_baseband(true);
    (void)afrx_start(&ops);
}

void tetra_radio_stop(void)
{
    if (afrx_running(&ops)) {
        afrx_stop();
    }
    trx_wide_baseband(false);
}

void tetra_radio_result(tetra_result_t *out)
{
    taskENTER_CRITICAL();
    memcpy(out, (const void *)&tetra_radio_view, sizeof(*out));
    taskEXIT_CRITICAL();
}

bool tetra_radio_cell(tetra_result_t *out)
{
    if (!afrx_running(&ops)) {
        return false;
    }
    tetra_radio_result(out);
    return out->locked && out->cell.sync_valid;
}
