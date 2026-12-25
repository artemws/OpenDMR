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
 * OpenDMR, service: the YSF (System Fusion) receiver and transmitter (ysf_radio.h, ysf/README.md).
 *
 * As P25's (p25_radio.c): the modem records its AF input (the FD6818's discriminator, no de-emphasis) at 38.4 kHz,
 * the 1 ms tick takes it at 19.2 kHz (p25_phy.c AFREC_19K2); the software receivers' task (afrx.c) gives those
 * every 1 ms to p25_demod.c set
 * up with YSF's 20-symbol sync (C4FM, 4800 symbols/s, root raised cosine 0.2: P25's receive filter is YSF's), whose
 * dibits go into ysf_core.c (frames, FICH, DCH, voice). Each V/D mode 2 or 1 frame's five AMBE+2 frames go through
 * our vocoder into the playback's queue of 20 ms frames (voice_play.c, the prompt FIFO); a VW (Voice FR) frame's five
 * IMBE frames through P25's IMBE decoder: a VW call's FICH switches the overlay to it (OVERLAY_YSF_VW: the P25
 * overlay's code, the state here kept), a DN call's back to the vocoder.
 *
 * The call: from a header (HC: CSD1 = the destination and the caller) or late, from a V/D frame with its FICH
 * decoded (the caller then from the FN 1 frame's DCH); ended by the terminator (TC) or CALL_TIMEOUT without a frame.
 *
 * Transmit (transmit(), the PTT): the recording stopped, the mic's 20 ms frames through our AMBE+2 encoder, five a
 * frame: the preamble (+3 -3), a header, V/D mode 2 frames (FN 0 .. 6, FT 6: the destination ALL as ten '*', our
 * callsign, ...), the last finished with silence, a terminator; the dibits through the P25 physical layer's transmit
 * FIFO (4800 symbols/s), the modem's 4FSK level scaled to YSF's +-2.7 kHz (ysf_tx_dev). A VW channel
 * (codeplug_channel_ysf_vw()): IMBE frames instead (P25's encoder), as an FTM-400D sends them: the sub-header (FN 0,
 * FT 1: CSD3 and two IMBE frames), FN 1 FT 1, then FN 0 FT 0, five a frame; no GPS (VW has no data channel).
 *
 * The receiver's state lives in the AMBE overlay's RAM after the vocoder's (ckcpu.ld .ysf_rx, as NXDN's).
 */

#include <string.h>

#include "FreeRTOS.h"
#include "task.h"
#include "systime.h"
#include "vocoder.h"
#include "dmr_compat.h"
#include "p25_phy.h"
#include "p25_radio.h"
#include "p25_demod.h"
#include "codeplug.h"
#include "ysf_core.h"
#include "imbe.h"
#include "ysf_gps.h"
#include "ysf_radio.h"
#include "position.h"
#include "ui.h"
#include "last_heard.h"
#include "voice_play.h"
#include "afrx.h"
#include "hotspot.h"

#define PCM_FRAMES    16  // 320 ms of decoded voice
#define PLAY_START    1   // frames queued before the playback starts, and the time from the first: the voice segments
#define PLAY_START_MS 20  // come 15 ms apart within a frame, 40 ms between frames (decoded as they come, ysf_core.c).
                          // Read in halves of 32 ms it took 40 ms (simulated: ~12 ms left; 10 ms ran out every
                          // ~0.8 s); read every 1 ms, 20 ms
#define CALL_TIMEOUT  350 // ms without a frame: the call ended (a frame is 100 ms)
#define VOICE_BAD     9   // V/D mode 2: a voice frame with more triplets split than this (of 27) played as silence
#define TX_LEAD_MAX   480 // dibits of preamble at most

#define OVERLAY_BSS __attribute__((section(".ysf_bss"))) // after the vocoder's RAM (ckcpu.ld), not zeroed

volatile ysf_radio_stats_t ysf_radio_stats;
// the 4FSK level (MODEM_MOD_SCALE_ONE 1024: P25's +-1.8 kHz) for YSF's +-2.7 kHz (wide; the standard's narrow is half)
volatile uint32_t ysf_tx_dev = 1536;
// dibits of preamble (+3 -3) before the header: 40 ms (an FTM-400D: ~42 ms). The first V/D frame is ready ~126 ms after
// the PTT and must be in the FIFO a block (30 ms) before the header has gone: 20 ms ran it dry (frames shifted, lost)
volatile uint32_t ysf_tx_lead = 192;
volatile uint32_t ysf_tx_low_power;    // not 0: 50 mW (tests with the radios side by side)
volatile uint32_t ysf_tx_stats[4];     // calls, frames, the longest AMBE encoding (us), underruns (the last call's)

// hunting: 17 of 20 signs right; the equaliser's middle tap YSF's (p25_demod.h)
static const p25_demod_sync DEMOD_SYNC = {YSF_SYNC, YSF_SYNC_DIBITS, 17, 259};

static p25_demod dm OVERLAY_BSS;
static ysf_rx rx OVERLAY_BSS;
static int16_t pcm[PCM_FRAMES][VOICE_PLAY_SAMPLES] OVERLAY_BSS; // the playback's queue
static uint8_t tx_dibits[YSF_FRAME_DIBITS] OVERLAY_BSS;
static uint8_t tx_ambe[5][9] OVERLAY_BSS;
static uint8_t tx_imbe[5][18] OVERLAY_BSS;
// VW's IMBE decoder, or its encoder while transmitting (the receiver starts afresh after a transmission: rx_init()):
// after the IMBE codec's own variables in the P25 overlay's RAM (ckcpu.ld .ysf_vw_bss), there while OVERLAY_YSF_VW is
static union {
    imbe_decoder dec;
    imbe_encoder enc;
} vw_codec __attribute__((section(".ysf_vw_bss")));
// the last frames' FICH and voice frames for tools over the cable (ysf/py): 4 FICH bytes, sync wrong, the voice
// errors (5), the 5 AMBE frames (45 bytes) = 55 bytes each
#define FRAME_LOG 64
uint8_t ysf_frame_log[FRAME_LOG][56] OVERLAY_BSS;
volatile uint32_t ysf_frame_log_n;

static volatile uint8_t tx_dgid; // the channel's (transmitted; any received, the call's shown)
static volatile bool tx_vw;      // the channel's: VW transmitted, else DN (either received)
static volatile bool tx_gps;     // our position in the DN calls (ysf_radio_set_gps())
static ysf_call_t call;
static TickType_t last_frame;
static uint32_t rx_frames_logged; // CC frames of the call in the delay log (p25_radio.c)
static volatile TickType_t heard_at;
static volatile bool heard;

/* ---- the call ---- */

static struct { // what the last heard list has of this call (nxdn_radio.c: the same)
    char src[11];
    char dst[11];
} listed;

static void call_publish(void)
{
    if (!call.active) {
        listed.src[0] = '\0'; // a new call of the same caller: to the top again
    } else if (call.src[0] && (strcmp(call.src, listed.src) || strcmp(call.dst, listed.dst))) {
        // "**********": all (a group call, CQ), as transmitted here
        last_heard_add_callsign(LAST_HEARD_TS_YSF, call.src, (strspn(call.dst, "*") == 10) ? "ALL" : call.dst);
        if (call.has_location) { // a position that came before the callsign (a late entry at FN6/FN7)
            last_heard_set_callsign_location(LAST_HEARD_TS_YSF, call.src, call.latitude_e5, call.longitude_e5);
        }
        memcpy(listed.src, call.src, sizeof(listed.src));
        memcpy(listed.dst, call.dst, sizeof(listed.dst));
    }

    ui_event_t ev = {.type = UI_EVENT_DATA, .what = UI_DATA_SIGNAL};

    ui_post(&ev);
}

static void call_begin(void)
{
    if (!call.active) {
        memset(&call, 0, sizeof(call));
        call.active = true;
        rx_frames_logged = 0;
        last_frame = xTaskGetTickCount();
        ysf_gps_reset();
        voice_play_prepare(); // the speaker on while the voice comes
        ysf_radio_stats.calls++;
        call_publish();
    }
}

static void call_end(void)
{
    call.active = false;
    voice_play_end(); // what is queued played out, then the speaker off
    call_publish();
}

static void set_text(char *to, const uint8_t *from)
{
    char s[11];
    ysf_callsign(from, s);
    if (strcmp(s, to)) {
        memcpy(to, s, sizeof(s));
        call_publish();
    }
}

/* ---- the voice ---- */

static int codec_of(bool vw)
{
    return vw ? OVERLAY_YSF_VW : OVERLAY_AMBE;
}

// The decoder (vw: IMBE, else AMBE) loaded if it isn't, and started afresh
static void decoder_start(bool vw)
{
    if (overlay_loaded() != codec_of(vw)) {
        overlay_claim(codec_of(vw));
    }
    if (vw) {
        imbe_dec_init(&vw_codec.dec);
    } else {
        vocoderReset();
    }
}

// A VW call from its sub-header: its two IMBE frames come 85 and 100 ms into the frame, the next frame's first 40 ms
// later; the playback (PLAY_START_MS after the first) then had ~5 ms to spare and ran dry once a call (measured). A
// frame of silence first: 25 ms.
static bool vw_lead;

static void silence(void)
{
    int16_t *out = voice_play_frame();
    if (out) {
        memset(out, 0, sizeof(pcm[0]));
        voice_play_put();
    }
}

// voice segment j: the frame's (V/D: rx.voice[j], played when good; VW: rx.imbe[j], the IMBE decoder repeats or mutes
// a bad one itself)
static void voice(int j, bool good)
{
    if (vw_lead) {
        vw_lead = false;
        if (rx.vw_sub) {
            silence();
        }
    }
    int16_t *out = voice_play_frame();
    if (!out) { // the playback fell behind: the newest frame dropped
        ysf_radio_stats.pcm_drops++;
        return;
    }
    uint32_t t0 = systime_get_us();
    bool is_vw = (rx.fich.dt == YSF_DT_VFR);
    if (call.muted || (overlay_loaded() != codec_of(is_vw))) { // (a mode the call's FICH didn't say: not decoded)
        memset(out, 0, sizeof(pcm[0]));
    } else if (is_vw) {
        uint8_t u88[88];
        imbe_errors e;
        imbe_decode_frame(rx.imbe[j], u88, &e);
        rx.voice_err[j] = (uint8_t)(e.bad ? 255 : e.etotal); // the frame log's
        imbe_dec_parms_frame(&vw_codec.dec, u88, &e, out);
    } else if (good) {
        vocoderDecodeFrame(rx.voice[j], out);
    } else {
        memset(out, 0, sizeof(pcm[0]));
    }
    uint32_t took = systime_get_us() - t0;
    if (took > ysf_radio_stats.dec_us_max) {
        ysf_radio_stats.dec_us_max = took;
    }
    voice_play_put();
    ysf_radio_stats.voice_frames++;
}

static void log_frame(void)
{
    uint8_t *l = ysf_frame_log[ysf_frame_log_n % FRAME_LOG];
    ysf_fich_pack(&rx.fich, l);
    l[4] = (uint8_t)(rx.sync_wrong | (rx.fich_ok ? 0 : 0x80));
    for (int j = 0; j < 5; j++) {
        l[5 + j] = (j < rx.voices) ? rx.voice_err[j] : 0xFF;
        memcpy(&l[10 + 9 * j], rx.voice[j], 9);
    }
    ysf_frame_log_n++;
}

static bool taken; // the frame being read belongs to the call (its FICH said so): its voice played, its DCH read

// a frame's FICH in (ysf_core.c decodes a frame as it comes): the call begins or ends now, not at the frame's end
static void on_fich(void)
{
    const ysf_fich_t *f = &rx.fich;
    taken = false;
    ysf_radio_stats.frames++;
    ysf_radio_stats.fich_bad = rx.fich_bad;
    if ((tx_dgid != 0) && (f->sc != tx_dgid)) { // another DG-ID than the channel's: counted, played all the same
        ysf_radio_stats.other_dgid++;
    }
    heard = true;
    heard_at = xTaskGetTickCount();
    bool vd = (f->dt == YSF_DT_VD1) || (f->dt == YSF_DT_VD2);
    bool is_vw = (f->dt == YSF_DT_VFR);
    if (f->fi == YSF_FI_TC) {
        if (call.active) {
            call_end();
        }
        return;
    }
    if ((f->fi != YSF_FI_HC) && (f->fi != YSF_FI_CC)) {
        return;
    }
    // a header, or late entry: a frame whose FICH decoded (a guessed one only within a call)
    if (!call.active && !rx.fich_ok) {
        return;
    }
    if (f->fi == YSF_FI_HC) {
        p25_ev_log(62, 0); // the delay log (p25_radio.c): a header's FICH received
    } else if (rx_frames_logged < 3) {
        p25_ev_log(63, (uint16_t)rx_frames_logged++); // a V/D frame's FICH received
    }
    bool fresh = !call.active;
    call_begin();
    if (fresh || (rx.fich_ok && (overlay_loaded() != codec_of(is_vw)))) { // a new call, or DN <-> VW within one
        decoder_start(is_vw);
    }
    if (fresh) {
        vw_lead = is_vw; // the call's first voice decides (voice())
    }
    taken = true;
    last_frame = xTaskGetTickCount();
    call.muted = !vd && !is_vw;
    call.vw = is_vw;
    call.dgid = f->sc;
}

// a voice segment of a V/D or VW frame in: played at once
static void on_voice(void)
{
    if (!taken) {
        return;
    }
    int j = rx.voice_j;
    last_frame = xTaskGetTickCount();
    voice(j, (rx.fich.dt == YSF_DT_VD1) ? (rx.voice_err[j] <= 6) : (rx.voice_err[j] <= VOICE_BAD));
}

// the frame's end: the callsigns from its data channel(s)
static void on_end(void)
{
    const ysf_fich_t *f = &rx.fich;
    if (rx.voices == 5) { // the last voice segment: in with the frame's end
        on_voice();
    }
    ysf_radio_stats.dch_bad = rx.dch_bad;
    ysf_radio_stats.rep_err = rx.rep_err;
    ysf_radio_stats.rep_bits = rx.rep_bits;
    log_frame();
    // The GPS position in the DT fields: DN's FN6/FN7 (10 bytes each) and V/D mode 1's FN3..FNft
    // (20 bytes each). Only a frame whose FICH and DCH decoded: a guessed FN or a bad CRC would
    // put the bytes in the wrong place.
    if (call.active && rx.fich_ok && rx.dch_ok[0] &&
        (((f->dt == YSF_DT_VD2) && ((f->fn == 6) || (f->fn == 7))) ||
         ((f->dt == YSF_DT_VD1) && (f->fn >= 3)))) {
        int32_t lat;
        int32_t lon;
        bool position = (f->dt == YSF_DT_VD2) ? ysf_gps_add_vd2(f->fn, f->ft, rx.dch[0], &lat, &lon)
                                              : ysf_gps_add_vd1(f->fn, f->ft, rx.dch[0], &lat, &lon);

        if (position && ((lat != 0) || (lon != 0))) { // 0,0: a station without a fix
            call.latitude_e5 = lat; // before has_location: a reader never takes it with old coordinates
            call.longitude_e5 = lon;
            call.has_location = true;
            if (call.src[0]) {
                last_heard_set_callsign_location(LAST_HEARD_TS_YSF, call.src, lat, lon);
            }
        }
    }
    if (!call.active || !rx.dch_ok[0] || ((f->fi != YSF_FI_HC) && !taken)) {
        return;
    }
    int source = ysf_caller_offset(f);
    if (source >= 0) {
        set_text(call.src, rx.dch[0] + source);
    }
    if (source == YSF_CALL_LEN || (f->dt == YSF_DT_VD2 && f->fn == 0)) {
        set_text(call.dst, rx.dch[0]);
    }
}

static void on_dibit(void *ctx, int d)
{
    (void)ctx;
    if (d == P25_DEMOD_LOST) {
        ysf_rx_reset(&rx);
        return;
    }
    switch (ysf_rx_dibit(&rx, (uint8_t)d)) {
    case YSF_RX_FICH:
        on_fich();
        break;
    case YSF_RX_VOICE:
        on_voice();
        break;
    case YSF_RX_FRAME:
        on_end();
        break;
    case YSF_RX_LOST:
        ysf_radio_stats.lost++;
        break;
    default:
        break;
    }
}

/* ---- the playback (voice_play.c) ---- */

static const voice_play_cfg_t play_cfg = {
    .frames = &pcm[0][0],
    .count = PCM_FRAMES,
    .start = PLAY_START,
    .start_ms = PLAY_START_MS,
    .underruns = &ysf_radio_stats.underruns,
    .agc = true,
};

/* ---- transmit ---- */

static void rx_init(void)
{
    p25_demod_init_sync(&dm, on_dibit, NULL, &DEMOD_SYNC);
    ysf_rx_init(&rx);
    memset(&call, 0, sizeof(call));
    decoder_start(overlay_loaded() == OVERLAY_YSF_VW); // (after a VW transmission: the encoder's state there)
}

// p25_phy_tx_put() has no room check: a frame put into a full FIFO would wrap and corrupt the stream the modem
// sends. One frame plus a block of margin leaves the interrupt room to take the last block of the previous frame.
static void tx_put_frame(const uint8_t *d)
{
    while (p25_phy_tx_room() < YSF_FRAME_DIBITS + 144) {
        vTaskDelay(pdMS_TO_TICKS(2));
    }
    p25_phy_tx_put(d, YSF_FRAME_DIBITS);
}

// VW's communication frames: the sub-header (FN 0, FT 1) with two IMBE frames, FN 1 FT 1, then FN 0 FT 0 (an
// FTM-400D's order, ysf/facts.md 4.5)
static void vw_fich(ysf_fich_t *f, uint32_t k)
{
    f->fn = (k == 1) ? 1 : 0;
    f->ft = (k <= 1) ? 1 : 0;
}

/* A transmission while the PTT stays held (afrx.c: the call ended, the playback and the recording off): the preamble
   and the header into the FIFO and the transmitter keyed (the first V/D frame comes 5 mic frames and their encoding
   later, ~110 ms: the preamble and the header cover that); then a frame for every 5 mic frames (VW: the sub-header
   after 2). The PTT released: the frame finished with silence, the terminator; once sent, back to receive. */
static void transmit(void)
{
    p25_ev_log(60, 0); // the delay log (p25_radio.c): YSF transmit() begins (the mic on)
    bool vw = tx_vw;
    if (overlay_loaded() != codec_of(vw)) {
        overlay_claim(codec_of(vw));
    }
    if (vw) {
        imbe_enc_init(&vw_codec.enc);
    } else {
        vocoderReset();
    }
    afrx_fifo_prepare(ysf_tx_dev);
    ysf_tx_stats[0]++;
    ysf_tx_stats[1] = 0;

    char src[16];
    codeplug_get_radio_name(src);
    src[YSF_CALL_LEN] = 0;
    const char *dst = "**********"; // ALL (group / CQ)
    // Our position in the DT1/DT2 fields: FT=7 when there is one, so FN7 is sent too.
    bool gps = false;
    uint8_t gps_dt[YSF_GPS_DT_LEN];

    if (tx_gps && !vw) { // (VW: no data channel)
        int32_t lat;
        int32_t lon;

        if (position_own(&lat, &lon) && ((lat != 0) || (lon != 0)) && ysf_gps_encode(lat, lon, gps_dt)) {
            gps = true;
        }
    }
    ysf_fich_t f = {.fi = YSF_FI_HC, .cs = 2, .cm = 0, .ft = (uint8_t)(vw ? 0 : (gps ? 7 : 6)),
                    .dt = (uint8_t)(vw ? YSF_DT_VFR : YSF_DT_VD2), .sc = (uint8_t)(tx_dgid & 0x7F)};
    uint8_t csd3[20];
    ysf_vw_csd3(YSF_RADIO_ID, csd3);

    uint32_t lead = (ysf_tx_lead > TX_LEAD_MAX) ? TX_LEAD_MAX : ysf_tx_lead;
    while (lead > 0) {
        uint32_t k = (lead > YSF_FRAME_DIBITS) ? YSF_FRAME_DIBITS : lead;
        while (p25_phy_tx_room() < YSF_FRAME_DIBITS + 144) {
            vTaskDelay(pdMS_TO_TICKS(2));
        }
        ysf_tx_preamble(tx_dibits, (int)k);
        p25_phy_tx_put(tx_dibits, (int)k);
        lead -= k;
    }
    ysf_tx_hc_tc(&f, YSF_FI_HC, dst, src, tx_dibits);
    tx_put_frame(tx_dibits);
    bool started = afrx_fifo_key(ysf_tx_low_power != 0);
    p25_ev_log(61, started); // the preamble and the header in, keyed
    int16_t mic[160];
    int halves = 0, nf = 0, fn = 0;
    bool ending = false;
    while (started) {
        if (!afrx_ptt_held()) {
            ending = true;
        }
        if (ending && (nf == 0)) {
            break;
        }
        bool frame = false;
        if (ending) {
            memset(mic, 0, sizeof(mic)); // silence to the end of the frame of 5
            frame = true;
        } else if (sound_mic_take(&mic[80 * halves])) {
            if (++halves == 2) {
                halves = 0;
                frame = true;
            }
        }
        if (!frame) {
            vTaskDelay(pdMS_TO_TICKS(2));
            continue;
        }
        uint32_t t0 = systime_get_us();
        // VW: the sub-header takes 2 IMBE frames (its 3 and 4), the others 5; the encoder's first frame comes one later
        int need = (vw && (ysf_tx_stats[1] == 0)) ? 2 : 5;
        if (vw) {
            uint8_t u88[88];
            if (!imbe_enc_frame(&vw_codec.enc, mic, u88)) {
                continue;
            }
            imbe_encode_frame(u88, tx_imbe[nf + 5 - need]);
        } else {
            vocoderEncodeFrame(mic, tx_ambe[nf]);
        }
        uint32_t us = systime_get_us() - t0;
        if (us > ysf_tx_stats[2]) {
            ysf_tx_stats[2] = us;
        }
        if (++nf < need) {
            continue;
        }
        nf = 0;
        if (vw) {
            vw_fich(&f, ysf_tx_stats[1]);
            ysf_tx_vw(&f, csd3, (const uint8_t(*)[18])tx_imbe, tx_dibits);
        } else {
            uint8_t dch[10];
            f.fn = (uint8_t)fn;
            ysf_vd2_dch_data(fn, dst, src, YSF_RADIO_ID, gps ? gps_dt : NULL, gps ? gps_dt + 10 : NULL, dch);
            ysf_tx_vd2(&f, dch, (const uint8_t(*)[9])tx_ambe, tx_dibits);
        }
        tx_put_frame(tx_dibits);
        if (ysf_tx_stats[1] < 3) {
            p25_ev_log(64, (uint16_t)ysf_tx_stats[1]); // a V/D frame into the FIFO (arg: its number in the call)
        }
        fn = (fn >= f.ft) ? 0 : fn + 1;
        ysf_tx_stats[1]++;
    }
    if (started) {
        if (vw) {
            f.ft = 0; // VW's TC: FT 0, as its HC
        }
        ysf_tx_hc_tc(&f, YSF_FI_TC, dst, src, tx_dibits);
        tx_put_frame(tx_dibits);
    }
    uint32_t underruns = afrx_fifo_finish(started);
    if (started) {
        ysf_tx_stats[3] = underruns;
    }
}

/* ---- a Wires-X room command (DTMF in the voice channels of V/D mode 2 frames) ----
   Sent as a one-shot data transmission through the receiver's task, like M17's packet mode: the frames go into the
   FIFO, the PTT is keyed once, then the last blocks are sent and the transmitter released. No audio is encoded and
   no DG-ID is touched: the hotspot's gateway reads the digits and switches the room itself. */
static const afrx_ops_t ops, hotspot_ops;
static uint8_t dtmf_seq[CODEPLUG_DTMF_CODE_LENGTH];
static uint8_t dtmf_len;

// The one-shot transmission pending, if any: DTMF or GPS. One value, claimed in a critical section, so two tasks
// asking at once cannot both pass the check and leave one of the two pending forever.
enum { DATA_NONE, DATA_DTMF, DATA_GPS };
static volatile uint8_t data_pending = DATA_NONE;

// A YSF position beacon: one short DN transmission (no voice) with the DT1/DT2 fields. The
// position is encoded when asked for, so it is the one the operator saw.
static uint8_t gps_dt[YSF_GPS_DT_LEN];
static volatile bool gps_ok;

// The gateway needs the same symbol in at least three consecutive slices (CDTMF::decodeVDMode2Slice()) and a
// symbol-free frame between digits to release the previous one. Four 100 ms frames per digit and one silence frame
// between them also survive a frame lost on the air; with the lead below about 4 seconds for the six-digit command.
#define DTMF_FRAMES_PER_DIGIT 4
#define DTMF_GAP_FRAMES       1
// Silence frames after the header, before the first digit: a hotspot coming from idle with DMR and YSF both enabled
// (MMDVM) missed ~0.9 s of the start whatever the preamble (late entry), the '#' with it. A command is not in a hurry
#define DTMF_LEAD_FRAMES 10

// The whole command is ~30 frames (~14400 dibits), far more than the 4096-dibit TX FIFO. Key the transmitter as soon
// as the FIFO is full enough, then append the remaining frames while the modem drains it (as the voice transmit()
// does). Waiting for room before keying would hang forever and leave tx_busy set: the next attempt then failed.
static bool dtmf_keyed, dtmf_abort;

static void dtmf_put_frame(const uint8_t *dibits)
{
    if (!dtmf_keyed && (p25_phy_tx_room() < YSF_FRAME_DIBITS + 144)) {
        dtmf_keyed = afrx_fifo_key(ysf_tx_low_power != 0);
        if (!dtmf_keyed) {
            dtmf_abort = true;
            return;
        }
    }
    while (p25_phy_tx_room() < YSF_FRAME_DIBITS + 144) {
        vTaskDelay(pdMS_TO_TICKS(2));
    }
    p25_phy_tx_put(dibits, YSF_FRAME_DIBITS);
}

static void gps_data(void);

// The pending transmission claimed, or false: DTMF or GPS already pending (the check and the set under one lock).
// The receiver is checked here too: a request that raced with ysf_radio_stop() must not leave a claim behind.
static bool data_claim(uint8_t what)
{
    bool claimed = false;

    taskENTER_CRITICAL();
    if ((data_pending == DATA_NONE) && afrx_running(&ops)) {
        data_pending = what;
        claimed = true;
    }
    taskEXIT_CRITICAL();
    return claimed;
}

static void dtmf_data(void)
{
    uint8_t length = dtmf_len;

    if (length == 0) {
        data_pending = DATA_NONE;
        return;
    }
    afrx_fifo_prepare(ysf_tx_dev);
    dtmf_keyed = false;
    dtmf_abort = false;
    char src[16];
    codeplug_get_radio_name(src);
    src[YSF_CALL_LEN] = 0;
    const char *dst = "**********"; // ALL, as the voice calls
    ysf_fich_t f = {.fi = YSF_FI_HC, .cs = 2, .cm = 0, .ft = 6, .dev = 0, .dt = YSF_DT_VD2,
                    .sc = (uint8_t)(tx_dgid & 0x7F)};

    uint32_t lead = (ysf_tx_lead > TX_LEAD_MAX) ? TX_LEAD_MAX : ysf_tx_lead;
    while (lead > 0) {
        uint32_t k = (lead > YSF_FRAME_DIBITS) ? YSF_FRAME_DIBITS : lead;
        while (p25_phy_tx_room() < YSF_FRAME_DIBITS + 144) {
            vTaskDelay(pdMS_TO_TICKS(2));
        }
        ysf_tx_preamble(tx_dibits, (int)k);
        p25_phy_tx_put(tx_dibits, (int)k);
        lead -= k;
    }
    ysf_tx_hc_tc(&f, YSF_FI_HC, dst, src, tx_dibits);
    dtmf_put_frame(tx_dibits);

    int fn = 0;
    uint8_t dch[10];
    static const uint8_t silence[5][9] = {{0}};
    for (int lead_frame = 0; lead_frame < DTMF_LEAD_FRAMES; lead_frame++) {
        f.fn = (uint8_t)fn;
        ysf_vd2_dch(fn, dst, src, YSF_RADIO_ID, dch);
        ysf_tx_vd2(&f, dch, silence, tx_dibits);
        dtmf_put_frame(tx_dibits);
        if (dtmf_abort) {
            goto done;
        }
        fn = (fn >= 6) ? 0 : fn + 1;
    }
    for (uint8_t i = 0; i < length; i++) {
        if (dtmf_abort) {
            goto done;
        }
        for (int repeat = 0; repeat < DTMF_FRAMES_PER_DIGIT; repeat++) {
            f.fn = (uint8_t)fn;
            ysf_vd2_dch(fn, dst, src, YSF_RADIO_ID, dch);
            ysf_tx_vd2_dtmf(&f, dch, dtmf_seq[i], tx_dibits);
            dtmf_put_frame(tx_dibits);
            if (dtmf_abort) {
                goto done;
            }
            fn = (fn >= 6) ? 0 : fn + 1;
        }
        // Without a gap the decoder keeps the key pressed and ignores the following digits.
        for (int gap = 0; (i + 1 < length) && (gap < DTMF_GAP_FRAMES); gap++) {
            f.fn = (uint8_t)fn;
            ysf_vd2_dch(fn, dst, src, YSF_RADIO_ID, dch);
            ysf_tx_vd2(&f, dch, silence, tx_dibits);
            dtmf_put_frame(tx_dibits);
            if (dtmf_abort) {
                goto done;
            }
            fn = (fn >= 6) ? 0 : fn + 1;
        }
    }
    // The end of transmission commits the sequence in the gateway (CDTMF::decodeVDMode2Slice(), end = true).
    ysf_tx_hc_tc(&f, YSF_FI_TC, dst, src, tx_dibits);
    if (!dtmf_keyed) {
        dtmf_keyed = afrx_fifo_key(ysf_tx_low_power != 0);
        if (!dtmf_keyed) {
            goto done;
        }
    }
    dtmf_put_frame(tx_dibits);

done:
    afrx_fifo_finish(dtmf_keyed);
    data_pending = DATA_NONE;
}

/* A position beacon: two DN cycles of silence with DT1/DT2 in FN6/FN7, so a receiver that joins
   late still gets one, then the terminator. Sent through the afrx task like the DTMF room command
   (the receiver is stopped first, the transmitter keyed when the FIFO is full). A PTT pressed while
   it goes out cuts it short: the operator talks, the beacon stops being sent. */
static void gps_data(void)
{
    static const uint8_t silence[5][9] = {{0}};

    gps_ok = false;
    if (afrx_ptt_held()) { // the operator's PTT came in before the beacon started: it is not sent
        data_pending = DATA_NONE;
        return;
    }
    afrx_fifo_prepare(ysf_tx_dev);
    dtmf_keyed = false;
    dtmf_abort = false;

    char src[16];
    codeplug_get_radio_name(src);
    src[YSF_CALL_LEN] = 0;
    const char *dst = "**********"; // ALL, as the voice calls
    ysf_fich_t f = {.fi = YSF_FI_HC, .cs = 2, .cm = 0, .ft = 7, .dev = 0, .dt = YSF_DT_VD2,
                    .sc = (uint8_t)(tx_dgid & 0x7F)};

    uint32_t lead = (ysf_tx_lead > TX_LEAD_MAX) ? TX_LEAD_MAX : ysf_tx_lead;
    while ((lead > 0) && !dtmf_abort) {
        uint32_t k = (lead > YSF_FRAME_DIBITS) ? YSF_FRAME_DIBITS : lead;

        if (afrx_ptt_held()) {
            dtmf_abort = true; // the PTT cut in before the beacon was keyed
            break;
        }
        while (p25_phy_tx_room() < YSF_FRAME_DIBITS + 144) {
            vTaskDelay(pdMS_TO_TICKS(2));
        }
        ysf_tx_preamble(tx_dibits, (int)k);
        p25_phy_tx_put(tx_dibits, (int)k);
        lead -= k;
    }
    bool started = false;
    if (!dtmf_abort) {
        ysf_tx_hc_tc(&f, YSF_FI_HC, dst, src, tx_dibits);
        dtmf_put_frame(tx_dibits);
        started = dtmf_keyed;
        if (!started) {
            started = afrx_fifo_key(ysf_tx_low_power != 0);
            if (started) {
                dtmf_keyed = true;
            } else {
                dtmf_abort = true;
            }
        }
    }

    for (int cycle = 0; started && (cycle < 2) && !dtmf_abort; cycle++) {
        for (int fn = 0; (fn < 8) && !dtmf_abort; fn++) {
            uint8_t dch[10];

            if (afrx_ptt_held()) { // the operator talks: stop the beacon at once
                dtmf_abort = true;
                break;
            }
            f.fn = (uint8_t)fn;
            ysf_vd2_dch_data(fn, dst, src, YSF_RADIO_ID, (fn == 6) ? gps_dt : NULL, (fn == 7) ? gps_dt + 10 : NULL,
                             dch);
            ysf_tx_vd2(&f, dch, silence, tx_dibits);
            dtmf_put_frame(tx_dibits);
        }
    }
    if (started && !dtmf_abort) {
        ysf_tx_hc_tc(&f, YSF_FI_TC, dst, src, tx_dibits);
        dtmf_put_frame(tx_dibits);
    }
    afrx_fifo_finish(started);
    gps_ok = started && !dtmf_abort;
    data_pending = DATA_NONE;
}

// The afrx data callback: one of the one-shot transmissions.
static void data(void)
{
    if (data_pending == DATA_GPS) {
        gps_data();
    } else if (data_pending == DATA_DTMF) {
        dtmf_data();
    }
}

bool ysf_radio_send_dtmf(const uint8_t *code)
{
    uint8_t length = 0;

    if (code == NULL) {
        return false;
    }
    while ((length < CODEPLUG_DTMF_CODE_LENGTH) && (code[length] != 0xFF)) {
        length++;
    }
    if ((length == 0) || afrx_transmitting() || !afrx_running(&ops)) {
        return false;
    }
    char name[9];
    codeplug_get_radio_name(name);
    if (!codeplug_name_is_callsign(name)) {
        return false; // sent from the radio name: none to send from
    }
    if (!data_claim(DATA_DTMF)) {
        return false; // a DTMF or GPS transmission is already pending
    }
    for (uint8_t i = 0; i < length; i++) {
        dtmf_seq[i] = (uint8_t)(code[i] & 0x0F); // after the claim: a second request must not change this command
    }
    dtmf_len = length;
    afrx_data();
    return true;
}

bool ysf_radio_send_gps_position(int32_t latitude_e5, int32_t longitude_e5)
{
    uint8_t encoded[YSF_GPS_DT_LEN];

    if (afrx_transmitting() || !afrx_running(&ops)) {
        return false;
    }
    char name[9];
    codeplug_get_radio_name(name);
    if (!codeplug_name_is_callsign(name)) {
        return false; // sent from the radio name: none to send from
    }
    if (((latitude_e5 == 0) && (longitude_e5 == 0)) || !ysf_gps_encode(latitude_e5, longitude_e5, encoded)) {
        return false;
    }
    if (!data_claim(DATA_GPS)) {
        return false; // a DTMF or GPS transmission is already pending
    }
    memcpy(gps_dt, encoded, sizeof(gps_dt)); // after the claim: a second request must not change this beacon
    gps_ok = false;
    afrx_data();
    return true;
}

bool ysf_radio_gps_busy(void)
{
    return data_pending == DATA_GPS;
}

bool ysf_radio_gps_ok(void)
{
    return gps_ok;
}

void ysf_radio_set_channel(uint8_t dgid, bool vw)
{
    tx_dgid = (dgid <= CODEPLUG_YSF_DGID_MAX) ? dgid : 0;
    tx_vw = vw;
}

void ysf_radio_set_gps(bool on)
{
    tx_gps = on;
}

void ysf_radio_transmit(bool on)
{
    if (afrx_running(&ops)) {
        afrx_ptt(on);
    }
}

bool ysf_radio_transmitting(void)
{
    return afrx_transmitting();
}

/* ---- receiving (afrx.c runs it) ---- */

static void samples(int16_t *x, int n)
{
    p25_demod_samples(&dm, x, n);
    ysf_radio_stats.demod_syncs = dm.syncs;
}

static void poll(void)
{
    if (call.active && ((xTaskGetTickCount() - last_frame) >= pdMS_TO_TICKS(CALL_TIMEOUT))) {
        call_end();
    }
}

static void end_call(void)
{
    if (call.active) {
        call_end();
    }
}

// the recording's samples until the task reads them (p25_phy.c afrec_ring(): the 1 ms tick writes)
#define REC_RING 1024
static int16_t rec_ring[REC_RING] OVERLAY_BSS;

static const afrx_ops_t ops = {
    .bw = AFREC_BW_FLAT, // no band-pass, no de-emphasis (the RRC is ours)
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
    .data = data,
    .stats = {
        .halves = &ysf_radio_stats.halves,
        .missed = &ysf_radio_stats.missed_halves,
        .busy_us_max = &ysf_radio_stats.busy_us_max,
    },
};

/* ---- the serial hotspot ---- */

#define HOTSPOT_TX_FRAMES 4
#define HOTSPOT_TX_MARGIN 144 // one physical layer block

_Static_assert(YSF_HOTSPOT_FRAME_BYTES * 4 == YSF_FRAME_DIBITS, "YSF frame dimensions");

static uint8_t hotspot_tx[HOTSPOT_TX_FRAMES][YSF_HOTSPOT_FRAME_BYTES];
static uint8_t hotspot_tx_head, hotspot_tx_count;
static volatile bool hotspot_tx_cancelled, hotspot_tx_keyed;
static volatile uint16_t hotspot_tx_delay;
static volatile bool hotspot_narrow;
static bool hotspot_rx_active;
static ysf_caller_t hotspot_callers[2];

static void hotspot_publish_caller(bool transmitting, const ysf_caller_t *info)
{
    taskENTER_CRITICAL();
    hotspot_callers[transmitting] = *info;
    taskEXIT_CRITICAL();
}

void ysf_radio_hotspot_caller(bool transmitting, ysf_caller_t *out)
{
    taskENTER_CRITICAL();
    *out = hotspot_callers[transmitting];
    taskEXIT_CRITICAL();
}

void ysf_radio_hotspot_config(uint16_t delay_ms, bool low_deviation)
{
    hotspot_tx_delay = delay_ms;
    hotspot_narrow = low_deviation;
}

void ysf_radio_hotspot_cancel(void)
{
    taskENTER_CRITICAL();
    hotspot_tx_cancelled = true;
    hotspot_tx_head = 0;
    hotspot_tx_count = 0;
    taskEXIT_CRITICAL();
}

bool ysf_radio_hotspot_ready(void)
{
    return afrx_running(&hotspot_ops) && !hotspot_tx_cancelled;
}

bool ysf_radio_hotspot_sending(void)
{
    return hotspot_tx_keyed;
}

uint8_t ysf_radio_hotspot_space(void)
{
    taskENTER_CRITICAL();
    uint8_t space = ysf_radio_hotspot_ready() ? HOTSPOT_TX_FRAMES - hotspot_tx_count : 0;
    taskEXIT_CRITICAL();
    return space;
}

bool ysf_radio_hotspot_enqueue(const uint8_t data[YSF_HOTSPOT_FRAME_BYTES])
{
    taskENTER_CRITICAL();
    bool room = ysf_radio_hotspot_ready() && (hotspot_tx_count < HOTSPOT_TX_FRAMES);
    if (room) {
        uint8_t tail = (hotspot_tx_head + hotspot_tx_count) % HOTSPOT_TX_FRAMES;
        memcpy(hotspot_tx[tail], data, YSF_HOTSPOT_FRAME_BYTES);
        hotspot_tx_count++;
    }
    taskEXIT_CRITICAL();
    return room;
}

static bool hotspot_take(void)
{
    uint8_t frame[YSF_HOTSPOT_FRAME_BYTES];

    taskENTER_CRITICAL();
    bool queued = hotspot_tx_count != 0;
    if (queued) {
        memcpy(frame, hotspot_tx[hotspot_tx_head], sizeof(frame));
        hotspot_tx_head = (hotspot_tx_head + 1) % HOTSPOT_TX_FRAMES;
        hotspot_tx_count--;
    }
    taskEXIT_CRITICAL();

    if (queued) {
        for (unsigned i = 0; i < sizeof(frame); i++) {
            for (unsigned j = 0; j < 4; j++) {
                tx_dibits[4 * i + j] = (frame[i] >> (6 - 2 * j)) & 3;
            }
        }
    }
    return queued;
}

static void hotspot_rx_end(void)
{
    if (hotspot_rx_active) {
        hotspot_ysf_rx(NULL, true);
        hotspot_rx_active = false;
        hotspot_publish_caller(false, &(ysf_caller_t){0});
    }
}

static void hotspot_dibit(void *ctx, int dibit)
{
    (void)ctx;
    if (dibit == P25_DEMOD_LOST) {
        hotspot_rx_end();
        ysf_rx_reset(&rx);
        return;
    }

    switch (ysf_rx_dibit(&rx, (uint8_t)dibit)) {
        case YSF_RX_FRAME: {
            bool ended = rx.fich_ok && rx.fich.fi == YSF_FI_TC;
            if (rx.fich_ok && !ended) {
                ysf_caller_t info;
                ysf_radio_hotspot_caller(false, &info);
                ysf_caller_update(&info, &rx.fich, rx.dch_ok[0] ? rx.dch[0] : NULL);
                hotspot_publish_caller(false, &info);
            } else if (ended) {
                hotspot_publish_caller(false, &(ysf_caller_t){0});
            }
            hotspot_ysf_rx(rx.dib, ended);
            last_frame = xTaskGetTickCount();
            hotspot_rx_active = !ended;
            break;
        }
        case YSF_RX_LOST:
            hotspot_rx_end();
            break;
        default:
            break;
    }
}

static void hotspot_rx_init(void)
{
    p25_demod_init_sync(&dm, hotspot_dibit, NULL, &DEMOD_SYNC);
    ysf_rx_init(&rx);
    hotspot_rx_active = false;
    hotspot_publish_caller(false, &(ysf_caller_t){0});
}

static void hotspot_poll(void)
{
    if (hotspot_rx_active && ((xTaskGetTickCount() - last_frame) >= pdMS_TO_TICKS(CALL_TIMEOUT))) {
        hotspot_rx_end();
    }

    taskENTER_CRITICAL();
    bool queued = hotspot_tx_count != 0;
    taskEXIT_CRITICAL();
    if (queued) {
        afrx_ptt(true);
    }
}

static void hotspot_transmit(void)
{
    afrx_ptt(false);
    if (!hotspot_ysf_tx_allowed() || !hotspot_take()) {
        return;
    }

    ysf_caller_t info = {0};
    ysf_caller_decode(&info, tx_dibits);
    hotspot_publish_caller(true, &info);
    afrx_fifo_prepare(hotspot_narrow ? ysf_tx_dev / 2 : ysf_tx_dev);
    // Limit lead-in to the capacity available before keying, and keep at least 40 ms.
    uint8_t lead_block[HOTSPOT_TX_MARGIN];
    unsigned lead = hotspot_tx_delay * 48u / 10u;
    if (lead < 192) {
        lead = 192;
    } else if (lead > YSF_FRAME_DIBITS) {
        lead = YSF_FRAME_DIBITS;
    }
    ysf_tx_preamble(lead_block, sizeof(lead_block));
    while (lead != 0) {
        unsigned count = lead < sizeof(lead_block) ? lead : sizeof(lead_block);
        p25_phy_tx_put(lead_block, count);
        lead -= count;
    }
    p25_phy_tx_put(tx_dibits, YSF_FRAME_DIBITS);
    bool keyed = !hotspot_tx_cancelled && afrx_fifo_key(false);
    hotspot_tx_keyed = keyed;
    while (keyed && !hotspot_tx_cancelled && p25_phy_tx_underrun == 0) {
        if (p25_phy_tx_room() >= YSF_FRAME_DIBITS + HOTSPOT_TX_MARGIN && hotspot_take()) {
            p25_phy_tx_put(tx_dibits, YSF_FRAME_DIBITS);
            ysf_caller_decode(&info, tx_dibits);
            hotspot_publish_caller(true, &info);
        } else if (p25_phy_tx_level() <= HOTSPOT_TX_MARGIN) {
            break;
        } else {
            vTaskDelay(pdMS_TO_TICKS(2));
        }
    }
    const bool cancelled = hotspot_tx_cancelled;
    if (keyed && cancelled) {
        p25_phy_tx_end();
    }
    afrx_fifo_finish(keyed && !cancelled);
    hotspot_tx_keyed = false;
}

static const afrx_ops_t hotspot_ops = {
    .bw = AFREC_BW_FLAT,
    .rate = AFREC_19K2, // the recording at 19.2 kHz (p25_phy.c)
    .ring = rec_ring,
    .ring_n = REC_RING,
    .overlay = OVERLAY_AMBE,
    .rx_init = hotspot_rx_init,
    .samples = samples,
    .poll = hotspot_poll,
    .end_call = hotspot_rx_end,
    .transmit = hotspot_transmit,
};

void ysf_radio_hotspot_start(void)
{
    ysf_radio_hotspot_cancel();
    hotspot_tx_cancelled = false;
    afrx_start(&hotspot_ops);
}

void ysf_radio_start(void)
{
    if (afrx_start(&ops)) {
        taskENTER_CRITICAL();
        data_pending = DATA_NONE;
        taskEXIT_CRITICAL();
        heard = false;
    }
}

void ysf_radio_stop(void)
{
    if (afrx_running(&hotspot_ops)) {
        ysf_radio_hotspot_cancel();
        afrx_stop();
        return;
    }
    if (!afrx_running(&ops)) {
        return;
    }
    afrx_stop();
    taskENTER_CRITICAL();
    data_pending = DATA_NONE; // asked, not sent: dropped
    taskEXIT_CRITICAL();
    gps_ok = false;
    call.active = false;
    call_publish();
}

bool ysf_radio_call(ysf_call_t *out)
{
    *out = call;
    return call.active;
}

bool ysf_radio_heard_within(uint32_t ms)
{
    return heard && ((xTaskGetTickCount() - heard_at) < pdMS_TO_TICKS(ms));
}
