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

// The mode identification receiver (#573, ident_radio.h). Each mode's own demodulator and frame receiver, as its
// receiver runs them, on the same recorded samples; a mode is taken once its frames decode (a CRC, FEC or a second
// sync where the first said), not on a sync alone:
//   DMR     a colour code twice the same (the slot type of a data burst, the EMB of a voice burst), TS from the CACH
//           (repeater) or the direct mode sync; the EMB's PI: encrypted
//   P25     a frame's NID (BCH): the NAC; the ALGID of an HDU / LDU2 not clear: encrypted
//   YSF     a FICH with its CRC: the DG-ID
//   NXDN    two frames with their LICH and SACCH (CRC) of the same RAN (NXDN48 and NXDN96 each their own)
//   D-STAR  a header with its P_FCS, or two data syncs (420 ms apart, as the voice frames count)
//   M17     a lock verified (an LSF's CRC, or two LICHs in a row: m17_demod_fast.c); the CAN once an LSF decodes
// All at once take too much of the CPU: the demodulators in two groups taken in turn (A: DMR, P25, YSF, D-STAR; B:
// NXDN48, NXDN96, M17: about the same load), a group kept while one of its demodulators is locked; each started
// afresh on its turn (their times count the samples they had).

#include <string.h>

#include "FreeRTOS.h"
#include "task.h"
#include "vocoder.h"
#include "afrx.h"
#include "p25_phy.h"
#include "dmr_demod.h"
#include "dmr_l2.h"
#include "p25_demod.h"
#include "p25_frame.h"
#include "ysf_core.h"
#include "nxdn_core.h"
#include "dstar_demod.h"
#include "dstar_core.h"
#include "m17_demod_fast.h"
#include "m17_core.h"
#include "ident_radio.h"

#define IDENT_BSS __attribute__((section(".ident_bss"))) // the overlay RAM (ckcpu.ld .ident_rx), not zeroed

#define GROUP_A_SAMPLES 12288 // 640 ms (19.2 kHz): DMR, P25, YSF, D-STAR (D-STAR's second data sync after 420 ms)
#define GROUP_B_SAMPLES 9830  // 512 ms: NXDN48, NXDN96 (a frame 80 / 40 ms; two needed), M17 (40 ms frames)
#define GROUP_HOLD_MAX  57600 // 3 s at most kept for a demodulator locked
#define HIT_KEEP_MS    1500 // another mode taken over the one found only after this long without it

volatile ident_radio_stats_t ident_radio_stats;
volatile uint32_t ident_all_at_once;

static const p25_demod_sync YSF_DEMOD_SYNC = {YSF_SYNC, YSF_SYNC_DIBITS, 17, 259}; // as ysf_radio.c

static struct {
    int16_t rrc_hist[2 * FSK4_RRC_TAPS];
    fsk4_fir rrc;          // DMR's, P25's and YSF's receive filter (the same), once for the three
    int16_t filtered[256]; // the samples through it
    dmr_demod dmr;
    p25_demod p25;
    p25_rx p25_rx;
    p25_demod ysf;
    ysf_rx ysf_rx;
    dstar_demod dstar;
    dstar_rx dstar_rx;
    m17_fast m17;
    m17_rx m17_rx;
    nxdn_rx nxdn[2]; // NXDN48, NXDN96
} s IDENT_BSS;

static ident_result_t result;
static TickType_t result_at;
static int group;          // 0: A, 1: B
static uint32_t group_samples; // samples of the group so far

// what each mode has seen toward taking it
static struct {
    int dmr_cc, dmr_cc_n;
    uint8_t dmr_ts;
    bool dmr_pi;
    int nxdn_ran[2], nxdn_n[2];
    int dstar_syncs;
} seen;

static void found(ident_mode_t mode, int value, uint8_t ts, bool encrypted)
{
    TickType_t now = xTaskGetTickCount();
    taskENTER_CRITICAL();
    if ((result.mode != IDENT_NONE) && (result.mode != mode) &&
        ((now - result_at) < pdMS_TO_TICKS(HIT_KEEP_MS))) {
        taskEXIT_CRITICAL();
        return;
    }
    if ((result.mode != mode) || (result.value != value) || (result.timeslot != ts) ||
        (result.encrypted != encrypted)) {
        result.mode = (uint8_t)mode;
        result.value = (int16_t)value;
        result.timeslot = ts;
        result.encrypted = encrypted;
        result.seq++;
    }
    result_at = now;
    taskEXIT_CRITICAL();
}

/* ---- DMR ---- */

// weight: a slot type (Golay (20,8)) 2, an EMB 1 (a random word passes the QR (16,7,6) one time in 4)
static void dmr_cc(int cc, int weight)
{
    if (cc == seen.dmr_cc) {
        seen.dmr_cc_n += weight;
    } else {
        seen.dmr_cc = cc;
        seen.dmr_cc_n = weight;
    }
    if (seen.dmr_cc_n >= 3) {
        found(IDENT_DMR, cc, seen.dmr_ts, seen.dmr_pi);
    }
}

static void on_burst(void *ctx, const dmr_burst_t *b)
{
    (void)ctx;
    uint8_t cc, dt, pi, lcss, at, tc;
    if (DMR_SYNC_IS_BS(b->sync) && dmr_tact(b->cach, &at, &tc, &lcss)) {
        seen.dmr_ts = (uint8_t)(tc + 1);
    } else if ((b->sync == DMR_SYNC_TS1_VOICE) || (b->sync == DMR_SYNC_TS1_DATA)) {
        seen.dmr_ts = 1;
    } else if ((b->sync == DMR_SYNC_TS2_VOICE) || (b->sync == DMR_SYNC_TS2_DATA)) {
        seen.dmr_ts = 2;
    }
    if (DMR_SYNC_IS_DATA(b->sync)) {
        if (dmr_slot_type(b->bits, &cc, &dt)) {
            dmr_cc(cc, 2);
        }
    } else if ((b->sync == DMR_SYNC_NONE) && (b->since_sync <= 11)) {
        // a voice superframe's bursts B .. F (or the other timeslot's: their EMB fails mostly)
        if (dmr_emb(b->bits, &cc, &pi, &lcss)) {
            if (cc == seen.dmr_cc) {
                seen.dmr_pi = (pi != 0);
            }
            dmr_cc(cc, 1);
        }
    }
}

/* ---- P25 ---- */

static void on_p25_dibit(void *ctx, int dibit)
{
    (void)ctx;
    if (dibit == P25_DEMOD_LOST) {
        p25_rx_init(&s.p25_rx, P25_NAC_ANY);
        return;
    }
    int duid = p25_rx_dibit(&s.p25_rx, (uint8_t)dibit);
    if (duid < 0) {
        return;
    }
    const p25_frame *f = &s.p25_rx.frame;
    bool encrypted = (result.mode == IDENT_P25) && result.encrypted;
    if (((duid == P25_DUID_HDU) || (duid == P25_DUID_LDU2)) && f->es.ok) {
        encrypted = (f->es.algid != P25_ALGID_CLEAR) && (f->es.algid != 0);
    }
    found(IDENT_P25, f->nac, 0, encrypted);
}

/* ---- YSF ---- */

static void on_ysf_dibit(void *ctx, int dibit)
{
    (void)ctx;
    if (dibit == P25_DEMOD_LOST) {
        ysf_rx_reset(&s.ysf_rx);
        return;
    }
    if ((ysf_rx_dibit(&s.ysf_rx, (uint8_t)dibit) == YSF_RX_FICH) && s.ysf_rx.fich_ok) {
        found(IDENT_YSF, s.ysf_rx.fich.sc, 0, false);
    }
}

/* ---- NXDN ---- */

static void on_nxdn_frame(void *ctx, const nxdn_frame_t *f)
{
    int k = (int)(intptr_t)ctx; // 0 NXDN48, 1 NXDN96
    if (!f->lich_ok || !f->sacch_ok) {
        return;
    }
    int ran = f->sacch_sr & 0x3F;
    if (ran == seen.nxdn_ran[k]) {
        seen.nxdn_n[k]++;
    } else {
        seen.nxdn_ran[k] = ran;
        seen.nxdn_n[k] = 1;
    }
    if (seen.nxdn_n[k] >= 2) {
        found(k ? IDENT_NXDN96 : IDENT_NXDN48, ran, 0, false);
    }
}

/* ---- D-STAR ---- */

static void on_dstar_bit(void *ctx, int bit)
{
    (void)ctx;
    if (bit == DSTAR_DEMOD_LOST) {
        dstar_rx_reset(&s.dstar_rx);
        seen.dstar_syncs = 0;
        return;
    }
    switch (dstar_rx_bit(&s.dstar_rx, bit)) {
    case DSTAR_RX_HEADER:
        if (s.dstar_rx.header_ok) {
            found(IDENT_DSTAR, -1, 0, false);
        }
        break;
    case DSTAR_RX_VOICE:
        if ((s.dstar_rx.voice_n == 1) && s.dstar_rx.sync_ok && (++seen.dstar_syncs >= 2)) {
            found(IDENT_DSTAR, -1, 0, false); // (the frame just in was 0, the one with the data sync)
        }
        break;
    case DSTAR_RX_LOST:
        seen.dstar_syncs = 0;
        break;
    default:
        break;
    }
}

/* ---- M17 ---- */

static void on_m17(void *ctx, int z)
{
    (void)ctx;
    if (z == M17_DEMOD_LOST) {
        m17_rx_reset(&s.m17_rx);
        return;
    }
    if (m17_rx_symbol(&s.m17_rx, (int8_t)z) == M17_RX_LSF) {
        const uint8_t *lsf = s.m17_rx.lsf; // TYPE: the CAN in bits 10 - 7 (m17_lsf_make())
        found(IDENT_M17, ((lsf[12] & 0x07) << 1) | (lsf[13] >> 7), 0, false);
    }
}

/* ---- the groups ---- */

static void group_init(int g)
{
    if (g == 0) {
        fsk4_fir_init(&s.rrc, fsk4_rrc_4800, s.rrc_hist, FSK4_RRC_TAPS, 12);
        dmr_demod_init(&s.dmr, on_burst, NULL);
        p25_demod_init(&s.p25, on_p25_dibit, NULL);
        p25_rx_init(&s.p25_rx, P25_NAC_ANY);
        p25_demod_init_sync(&s.ysf, on_ysf_dibit, NULL, &YSF_DEMOD_SYNC);
        ysf_rx_init(&s.ysf_rx);
        dstar_demod_init(&s.dstar, on_dstar_bit, NULL);
        dstar_rx_init(&s.dstar_rx);
        seen.dmr_cc = -1;
        seen.dmr_cc_n = 0;
        seen.dmr_ts = 0;
        seen.dmr_pi = false;
        seen.dstar_syncs = 0;
    } else {
        for (int k = 0; k < 2; k++) {
            nxdn_rx_init(&s.nxdn[k], on_nxdn_frame, (void *)(intptr_t)k, k == 1);
            seen.nxdn_ran[k] = -1;
            seen.nxdn_n[k] = 0;
        }
        m17_fast_init(&s.m17, on_m17, NULL);
        m17_rx_init(&s.m17_rx);
    }
}

static bool group_locked(int g)
{
    if (g == 0) {
        return s.dmr.locked || s.p25.locked || s.ysf.locked || s.dstar.locked;
    }
    return (s.nxdn[0].state != 0) || (s.nxdn[1].state != 0) || s.m17.locked;
}

static void rx_init(void)
{
    memset(&seen, 0, sizeof(seen));
    group = 0;
    group_samples = 0;
    group_init(0);
    group_init(1);
}

static void samples(int16_t *x, int n)
{
    bool all = ident_all_at_once != 0;
    if (all || (group == 0)) {
        for (int k = 0; k < n; k++) {
            s.filtered[k] = fsk4_clip16(fsk4_fir_step(&s.rrc, x[k]));
        }
        dmr_demod_filtered(&s.dmr, s.filtered, n);
        p25_demod_filtered(&s.p25, s.filtered, n);
        p25_demod_filtered(&s.ysf, s.filtered, n);
        dstar_demod_samples(&s.dstar, x, n);
    }
    if (all || (group == 1)) {
        nxdn_rx_samples(&s.nxdn[0], x, n);
        nxdn_rx_samples(&s.nxdn[1], x, n);
        m17_fast_samples(&s.m17, x, n);
        if (s.m17.locked && s.m17.verified && (result.mode != IDENT_M17)) {
            found(IDENT_M17, -1, 0, false); // the CAN not known yet
        }
    }
    group_samples += (uint32_t)n;
}

// every few ms: a group's turn over (counted in the samples it had)
static void poll(void)
{
    if (ident_all_at_once) {
        return;
    }
    bool mine = false; // the mode found is the group's and still heard: keep it
    if ((result.mode != IDENT_NONE) && ((xTaskGetTickCount() - result_at) < pdMS_TO_TICKS(HIT_KEEP_MS))) {
        bool b = (result.mode == IDENT_NXDN48) || (result.mode == IDENT_NXDN96) || (result.mode == IDENT_M17);
        mine = (group == 1) == b;
    }
    uint32_t turn = group ? GROUP_B_SAMPLES : GROUP_A_SAMPLES;
    if (mine || (group_samples < turn) || (group_locked(group) && (group_samples < GROUP_HOLD_MAX))) {
        return;
    }
    group ^= 1;
    group_samples = 0;
    group_init(group);
    ident_radio_stats.switches++;
}

// the recording's samples until the task reads them (p25_phy.c afrec_ring(): the 1 ms tick writes)
#define REC_RING 1024
static int16_t rec_ring[REC_RING] IDENT_BSS;

static const afrx_ops_t ops = {
    .bw = AFREC_BW_FLAT, // no band-pass, no de-emphasis (each demodulator its own filter)
    .rate = AFREC_19K2, // the recording at 19.2 kHz (p25_phy.c)
    .ring = rec_ring,
    .ring_n = REC_RING,
    .overlay = OVERLAY_IDENT,
    .rx_init = rx_init,
    .samples = samples,
    .poll = poll,
    .stats = {
        .halves = &ident_radio_stats.halves,
        .missed = &ident_radio_stats.missed,
        .busy_us_max = &ident_radio_stats.busy_us_max,
        .busy_us_sum = &ident_radio_stats.busy_us_sum,
    },
};

void ident_radio_start(void)
{
    taskENTER_CRITICAL();
    memset(&result, 0, sizeof(result));
    taskEXIT_CRITICAL();
    (void)afrx_start(&ops);
}

void ident_radio_stop(void)
{
    if (afrx_running(&ops)) {
        afrx_stop();
    }
}

void ident_radio_result(ident_result_t *out)
{
    taskENTER_CRITICAL();
    *out = result;
    taskEXIT_CRITICAL();
}
