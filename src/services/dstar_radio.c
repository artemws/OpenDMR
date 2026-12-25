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
 * OpenDMR, service: the D-STAR receiver (dstar_radio.h, dstar/README.md).
 *
 * As the YSF receiver (ysf_radio.c): the modem records its AF input (the FD6818's discriminator, no de-emphasis) at
 * 38.4 kHz, the 1 ms tick takes it at 19.2 kHz (p25_phy.c AFREC_19K2); the software receivers' task (afrx.c) gives
 * those every 1 ms to dstar_demod.c
 * (GMSK), whose bits go into dstar_core.c. Each voice frame's AMBE 3600x2400 goes through our vocoder into the
 * playback's queue of 20 ms frames (voice_play.c, the prompt FIFO).
 *
 * The call: from a header with a good P_FCS, or late from voice frames once a second data sync confirms them (the
 * callsigns then from the header resent in the slow data, if the sender resends it); ended by the end pattern or
 * CALL_TIMEOUT without a frame.
 *
 * Transmit (transmit(), the PTT): the recording stopped, the mic's 20 ms frames through our vocoder's D-STAR encoder:
 * the bit sync, the frame sync, the header (from the radio's callsign; YOUR, MY2 and the repeater or hotspot from the
 * D-STAR settings block and the channel's flag: route()), voice frames with the header resent and the settings' message
 * in their slow data, the end pattern; the bits through the P25 physical layer's transmit FIFO (4800 symbols/s,
 * only +3 and -3), the modem's 4FSK level scaled to D-STAR's +-1.2 kHz (dstar_tx_dev).
 *
 * The receiver's state lives in the AMBE overlay's RAM after the vocoder's (ckcpu.ld .dstar_rx, as YSF's).
 */

#include <stdio.h>
#include <string.h>

#include "FreeRTOS.h"
#include "task.h"
#include "systime.h"
#include "vocoder.h"
#include "p25_phy.h"
#include "p25_radio.h"
#include "dstar_core.h"
#include "dstar_demod.h"
#include "dstar_radio.h"
#include "dstar_lists.h"
#include "ui.h"
#include "last_heard.h"
#include "voice_play.h"
#include "afrx.h"
#include "ambe.h"
#include "codeplug.h"
#include "custom_data.h"
#include "dmr_compat.h"

#define PCM_FRAMES    16  // 320 ms of decoded voice
#define FRAME_LOG     64  // the last voice frames as received (12 bytes as on air), for tools over the cable
#define PLAY_START    2   // frames queued before the playback starts (a frame every 20 ms, the recording read every
#define PLAY_START_MS 20  // 1 ms), and the time after the first
#define CALL_TIMEOUT  300 // ms without a frame: the call ended

#define OVERLAY_BSS __attribute__((section(".dstar_bss"))) // after the vocoder's RAM (ckcpu.ld), not zeroed

volatile dstar_radio_stats_t dstar_radio_stats;

static dstar_demod dm OVERLAY_BSS;
static dstar_rx rx OVERLAY_BSS;
static int16_t pcm[PCM_FRAMES][VOICE_PLAY_SAMPLES] OVERLAY_BSS; // the playback's queue
// every voice frame (in a call or not), dstar/py/hs_rx.py compares them with the frames sent
uint8_t dstar_frame_log[FRAME_LOG][12] OVERLAY_BSS;
volatile uint32_t dstar_frame_log_n;

static dstar_call_t call;
static uint32_t rx_frames_logged; // voice frames of the call in the delay log
static bool header_seen; // this transmission's header received (voice frames follow it), until the end / lost
static TickType_t last_frame;
static volatile bool heard;          // a header or a voice frame since the start (the scan)
static volatile TickType_t heard_at;

/* ---- the call ---- */

static struct { // what the last heard list has of this call (nxdn_radio.c: the same)
    char src[9];
    char dst[9];
} listed;

static void call_publish(void)
{
    if (!call.active) {
        listed.src[0] = '\0'; // a new call of the same caller: to the top again
    } else if (call.my1[0] && (strcmp(call.my1, listed.src) || strcmp(call.ur, listed.dst))) {
        last_heard_add_callsign(LAST_HEARD_TS_DSTAR, call.my1, call.ur);
        memcpy(listed.src, call.my1, sizeof(listed.src));
        memcpy(listed.dst, call.ur, sizeof(listed.dst));
    }

    ui_event_t ev = {.type = UI_EVENT_DATA, .what = UI_DATA_SIGNAL};

    ui_post(&ev);
}

static void call_begin(void)
{
    if (!call.active) {
        memset(&call, 0, sizeof(call));
        call.active = true;
        last_frame = xTaskGetTickCount();
        vocoderReset();
        rx_frames_logged = 0;
        voice_play_prepare(); // the speaker on while the voice comes
        dstar_radio_stats.calls++;
        call_publish();
    }
}

static void call_end(void)
{
    call.active = false;
    voice_play_end(); // what is queued played out, then the speaker off
    call_publish();
}

// the callsigns from rx.header (received or resent)
static void take_header(void)
{
    dstar_call_t c = call;
    dstar_field(&rx.header[DSTAR_H_MY1], 8, c.my1);
    dstar_field(&rx.header[DSTAR_H_MY2], 4, c.my2);
    dstar_field(&rx.header[DSTAR_H_YOUR], 8, c.ur);
    dstar_field(&rx.header[DSTAR_H_RPT1], 8, c.rpt1);
    dstar_field(&rx.header[DSTAR_H_RPT2], 8, c.rpt2);
    c.header = true;
    if (memcmp(&c, &call, sizeof(c))) {
        call = c;
        call_publish();
    }
}

/* ---- the voice ---- */

static void voice(const uint8_t ambe[9])
{
    int16_t *out = voice_play_frame();
    if (!out) { // the playback fell behind: the newest frame dropped
        dstar_radio_stats.pcm_drops++;
        return;
    }
    uint8_t d49[49];
    dstar_radio_stats.voice_errs += (uint32_t)ambe_dstar_decode_frame(ambe, d49); // C0 and C1's corrections
    uint32_t t0 = systime_get_us();
    vocoderDecodeFrameDstar(ambe, out);
    uint32_t took = systime_get_us() - t0;
    if (took > dstar_radio_stats.dec_us_max) {
        dstar_radio_stats.dec_us_max = took;
    }
    voice_play_put();
    dstar_radio_stats.voice_frames++;
}

static void on_voice(void)
{
    int n = (rx.voice_n + 20) % 21; // the frame just in (0: the one with the data sync)
    if (!call.active) {
        // late entry: once the next data sync confirms the frames (the first one found them; noise matches a data
        // sync within a bit every ~10 s), or at once when that sync was exact and the first frame's AMBE needed at
        // most one correction (random bits: ~1 in 10^5 frames; an exact sync in noise ~once an hour)
        uint8_t d49[49];
        bool sure = (n == 1) && (rx.late_sync_errors == 0) && (ambe_dstar_decode_frame(rx.voice, d49) <= 1);
        if (!header_seen && !((n == 0) && rx.sync_ok) && !sure) {
            return;
        }
        call_begin();
        if (rx.header_ok) { // resent in the slow data before the call began
            take_header();
        }
    }
    last_frame = xTaskGetTickCount();
    heard_at = last_frame;
    heard = true;
    voice(rx.voice);
    if (rx.header_resent) {
        take_header();
    }
    if (rx.msg_new) {
        memcpy(call.msg, rx.msg, sizeof(call.msg));
        call_publish();
    }
}

static void counters(void)
{
    dstar_radio_stats.headers = rx.headers;
    dstar_radio_stats.headers_bad = rx.headers_bad;
    dstar_radio_stats.frames = rx.frames;
    dstar_radio_stats.syncs_missed = rx.syncs_missed;
    dstar_radio_stats.lost = rx.lost;
    dstar_radio_stats.ends = rx.ends;
    dstar_radio_stats.resent = rx.resent;
}

static void on_bit(void *ctx, int bit)
{
    (void)ctx;
    if (bit == DSTAR_DEMOD_LOST) {
        dstar_rx_reset(&rx);
        header_seen = false;
        return;
    }
    switch (dstar_rx_bit(&rx, bit)) {
    case DSTAR_RX_HEADER:
        p25_ev_log(73, rx.header_ok); // the delay log: a header received (arg: its P_FCS right)
        header_seen = rx.header_ok;
        if (rx.header_ok) {
            heard_at = xTaskGetTickCount();
            heard = true;
            call_begin();
            take_header();
        }
        break;
    case DSTAR_RX_VOICE:
        if (call.active && (rx_frames_logged < 3)) {
            p25_ev_log(74, (uint16_t)rx_frames_logged++); // a voice frame of the call received
        }
        memcpy(dstar_frame_log[dstar_frame_log_n % FRAME_LOG], rx.buf, 12);
        dstar_frame_log_n++;
        on_voice();
        break;
    case DSTAR_RX_END:
    case DSTAR_RX_LOST:
        header_seen = false;
        if (call.active) {
            call_end();
        }
        break;
    default:
        return;
    }
    counters();
}

/* ---- the playback (voice_play.c) ---- */

static const voice_play_cfg_t play_cfg = {
    .frames = &pcm[0][0],
    .count = PCM_FRAMES,
    .start = PLAY_START,
    .start_ms = PLAY_START_MS,
    .underruns = &dstar_radio_stats.underruns,
    .agc = true,
};

/* ---- receiving (afrx.c runs it) ---- */

static void rx_init(void)
{
    dstar_demod_init(&dm, on_bit, NULL);
    dstar_rx_init(&rx);
    memset(&call, 0, sizeof(call));
    header_seen = false;
    vocoderReset();
}

static void samples(int16_t *x, int n)
{
    dstar_demod_samples(&dm, x, n);
    dstar_radio_stats.demod_syncs = dm.syncs;
    dstar_radio_stats.demod_lost = dm.lost;
}

static void poll(void)
{
    if (call.active && ((xTaskGetTickCount() - last_frame) >= pdMS_TO_TICKS(CALL_TIMEOUT))) {
        header_seen = false;
        call_end();
    }
}

static void end_call(void)
{
    if (call.active) {
        call_end();
    }
}

/* ---- transmit ---- */

#define TX_LEAD_MAX 640 // bits of bit sync at most (133 ms; tx_bits_buf holds 660)

// the 4FSK level (MODEM_MOD_SCALE_ONE 1024: P25's +-1.8 kHz) for D-STAR's +-1.2 kHz (GMSK, h 0.5 at 4800 bit/s): only
// the outer symbols are sent (a 1 +3, a 0 -3); the chip shapes them with its raised cosine, not D-STAR's Gaussian
volatile uint32_t dstar_tx_dev = 683;
volatile uint32_t dstar_tx_low_power;    // not 0: 50 mW (tests with the radios side by side)
// bits of bit sync (1010...) before the frame sync: the standard's 64 (13 ms); the hotspot (MMDVM_HS) received the
// header with 32 to 320, 3 of 3 each. 160 cost 20 ms of voice delay for nothing (2026-12-03: 310 - 326 ms PTT to voice)
volatile uint32_t dstar_tx_lead = 64;
dstar_route_t dstar_tx_route = {"CQCQCQ", "DIRECT", "DIRECT", ""};
volatile uint32_t dstar_tx_route_fixed;
volatile uint32_t dstar_tx_stats[4];     // calls, frames, the longest AMBE encoding (us), underruns (the last call's)

/* ---- the route: the settings and the channel's flag ---- */

static volatile bool via_repeater;
static volatile uint8_t repeater_number; // the channel's (#592): 0 the settings', else of the D-STAR repeater list
static char your_picked[9];              // YOUR picked on the radio (#524), "" none: the settings'

void dstar_radio_set_channel(bool on, int repeater)
{
    via_repeater = on;
    repeater_number = (uint8_t)(((repeater > 0) && (repeater <= DSTAR_REPEATERS_MAX)) ? repeater : 0);
}

void dstar_radio_set_your(const char *your)
{
    snprintf(your_picked, sizeof(your_picked), "%s", your ? your : "");
}

// n characters of a settings field into out (n + 1): NUL and 0xFF (never written) as spaces, trailing spaces cut
static void field(const char *in, int n, char *out)
{
    int len = 0;
    for (int i = 0; i < n; i++) {
        char c = in[i];
        out[i] = ((c >= 0x20) && (c < 0x7F)) ? c : ' ';
        if (out[i] != ' ') {
            len = i + 1;
        }
    }
    out[len] = 0;
}

static void dstar_settings_load(dstar_settings_t *s)
{
    uint32_t length;
    if (!custom_data_find(CUSTOM_DATA_TYPE_DSTAR, &length) || (length != sizeof(*s)) ||
        !custom_data_read(CUSTOM_DATA_TYPE_DSTAR, (uint8_t *)s, sizeof(*s)) || (s->version != DSTAR_SETTINGS_VERSION)) {
        memset(s, 0, sizeof(*s));
    }
}

// A repeater's callsign and module: that number of the list when it has it, else the settings' (false: none)
static bool repeater_of(int number, const dstar_settings_t *s, char call[9], char *module)
{
    if ((number > 0) && dstar_repeater_get(number, call, module)) {
        return true;
    }
    field(s->rpt_call, 8, call);
    *module = s->module;
    return call[0] && (s->module >= 'A') && (s->module <= 'Z');
}

void dstar_radio_repeater(int number, char *out, int size)
{
    dstar_settings_t s;
    char call[9], module;
    dstar_settings_load(&s);
    if (repeater_of(number, &s, call, &module)) {
        snprintf(out, (size_t)size, "%s %c", call, module);
    } else {
        snprintf(out, (size_t)size, "-");
    }
}

// The settings' YOUR read once: the screens ask on every draw, and the settings change only with a CPS write (a
// restart after)
const char *dstar_radio_your(void)
{
    static char your[9];
    static bool loaded = false;
    if (your_picked[0]) {
        return your_picked;
    }
    if (!loaded) {
        dstar_settings_t s;
        dstar_settings_load(&s);
        field(s.your, 8, your);
        loaded = true;
    }
    return your[0] ? your : "CQCQCQ";
}

// the route of a transmission now (dstar_tx_route), the message into msg (21)
static void route(dstar_route_t *r, char *msg)
{
    dstar_settings_t s;
    dstar_settings_load(&s);
    field(s.message, 20, msg);
    if (dstar_tx_route_fixed) {
        *r = dstar_tx_route;
        return;
    }
    memset(r, 0, sizeof(*r));
    snprintf(r->your, sizeof(r->your), "%s", dstar_radio_your());
    field(s.my2, 4, r->my2);
    char call[9], module;
    if (via_repeater && repeater_of(repeater_number, &s, call, &module)) {
        snprintf(r->rpt1, sizeof(r->rpt1), "%-7.7s%c", call, module); // "VA3BPF B"
        snprintf(r->rpt2, sizeof(r->rpt2), "%-7.7sG", call);            // "VA3BPF G"
    } else {
        strcpy(r->rpt1, "DIRECT");
        strcpy(r->rpt2, "DIRECT");
    }
    dstar_tx_route = *r;
}

static uint8_t tx_bits_buf[DSTAR_HEADER_BITS] OVERLAY_BSS;

// n bits (one a byte) into the physical layer's FIFO as symbols (dibit 01 +3 for a 1, 11 -3 for a 0), a block of 144
// at most at a time with a block of room to spare (p25_phy_tx_put() does not check)
static void tx_bits(const uint8_t *bits, int n)
{
    uint8_t d[144];
    while (n > 0) {
        int k = (n > 144) ? 144 : n;
        while (p25_phy_tx_room() < (uint32_t)(k + 144)) {
            vTaskDelay(pdMS_TO_TICKS(2));
        }
        for (int i = 0; i < k; i++) {
            d[i] = bits[i] ? 1 : 3;
        }
        p25_phy_tx_put(d, k);
        bits += k;
        n -= k;
    }
}

/* A transmission while the PTT stays held (afrx.c: the call ended, the playback and the recording off): the bit sync,
   the frame sync and the header (~150 ms) into the FIFO and the transmitter keyed; then a voice frame for every 20 ms
   of the mic (the first after two: the encoder's frame of delay) with its slow data (the header resent, the data
   sync every 21st). The PTT released: the end pattern; once sent, back to receive. */
static void transmit(void)
{
    p25_ev_log(70, 0); // the delay log (p25_radio.c): D-STAR transmit() begins (the mic on)
    vocoderReset();
    afrx_fifo_prepare(dstar_tx_dev);
    dstar_tx_stats[0]++;
    dstar_tx_stats[1] = 0;

    char my1[16];
    codeplug_get_radio_name(my1);
    my1[8] = 0;
    uint8_t h[DSTAR_HEADER_BYTES];
    dstar_route_t r;
    char msg[21];
    route(&r, msg);
    r.your[8] = r.rpt1[8] = r.rpt2[8] = r.my2[4] = 0;
    dstar_header_make(h, my1, r.my2, r.your, r.rpt1, r.rpt2);

    int lead = (dstar_tx_lead > TX_LEAD_MAX) ? TX_LEAD_MAX : (int)(dstar_tx_lead & ~1u);
    for (int i = 0; i < lead; i++) {
        tx_bits_buf[i] = (uint8_t)!(i & 1); // 1010...
    }
    tx_bits(tx_bits_buf, lead);
    tx_bits(dstar_frame_sync, DSTAR_SYNC_BITS);
    dstar_header_encode(h, tx_bits_buf);
    tx_bits(tx_bits_buf, DSTAR_HEADER_BITS);
    bool started = afrx_fifo_key(dstar_tx_low_power != 0);
    p25_ev_log(71, started); // the bit sync, the frame sync and the header in, keyed
    int16_t mic[160];
    int halves = 0;
    uint32_t n = 0;
    while (started && afrx_ptt_held()) {
        if (!sound_mic_take(&mic[80 * halves])) {
            vTaskDelay(pdMS_TO_TICKS(2));
            continue;
        }
        if (++halves < 2) {
            continue;
        }
        halves = 0;
        uint8_t frame[12];
        uint32_t t0 = systime_get_us();
        bool have = vocoderEncodeFrameDstar(mic, frame);
        uint32_t us = systime_get_us() - t0;
        if (us > dstar_tx_stats[2]) {
            dstar_tx_stats[2] = us;
        }
        if (!have) {
            continue; // the encoder's first frame
        }
        dstar_tx_slow_data(h, msg, n, &frame[9]);
        dstar_bits_of(frame, 12, tx_bits_buf);
        tx_bits(tx_bits_buf, DSTAR_FRAME_BITS);
        if (n < 3) {
            p25_ev_log(72, (uint16_t)n); // a voice frame into the FIFO (arg: its number in the call)
        }
        n++;
        dstar_tx_stats[1] = n;
    }
    if (started) {
        tx_bits(dstar_end_pattern, DSTAR_END_BITS);
    }
    uint32_t underruns = afrx_fifo_finish(started);
    if (started) {
        dstar_tx_stats[3] = underruns;
    }
}

void dstar_radio_transmit(bool on)
{
    afrx_ptt(on);
}

bool dstar_radio_transmitting(void)
{
    return afrx_transmitting();
}

// the recording's samples until the task reads them (p25_phy.c afrec_ring(): the 1 ms tick writes)
#define REC_RING 1024
static int16_t rec_ring[REC_RING] OVERLAY_BSS;

static const afrx_ops_t ops = {
    .bw = AFREC_BW_FLAT, // no band-pass, no de-emphasis
    .rate = AFREC_19K2, // the recording at 19.2 kHz (p25_phy.c)
    .ring = rec_ring,
    .ring_n = REC_RING,
    .overlay = OVERLAY_AMBE,
    .play = &play_cfg,
    .rx_init = rx_init,
    .samples = samples,
    .poll = poll,
    .end_call = end_call,
    .transmit = transmit,
    .stats = {
        .halves = &dstar_radio_stats.halves,
        .missed = &dstar_radio_stats.missed_halves,
        .busy_us_max = &dstar_radio_stats.busy_us_max,
    },
};

void dstar_radio_start(void)
{
    if (afrx_start(&ops)) {
        heard = false;
    }
}

bool dstar_radio_heard_within(uint32_t ms)
{
    return heard && ((xTaskGetTickCount() - heard_at) < pdMS_TO_TICKS(ms));
}

void dstar_radio_stop(void)
{
    if (!afrx_running(&ops)) {
        return;
    }
    afrx_stop();
    call.active = false;
    call_publish();
}

bool dstar_radio_call(dstar_call_t *out)
{
    *out = call;
    return call.active;
}
