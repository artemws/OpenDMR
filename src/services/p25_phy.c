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
 * OpenDMR, service: the HR_C7000 physical layer, receive and transmit (HR_C7000 user guide v2.7, "Physical layer
 * reception" / "transmission", Tables 46 - 49, Figures 70, 71; docs/p25.md). Receive: WORK_MODE 0x02 (continuous),
 * LAYER2_CONTROL 0x40, LAYER2_TXRX_CTRL 0x41; every 30 ms the system interrupt 0x800 with RX_TYPE_INFO and 288 bits in
 * the receive RAM at 0x30 .. 0x53. Transmit: below.
 */

#include <string.h>

#include "FreeRTOS.h"
#include "task.h"
#include "hw.h"
#include "dmr_compat.h"
#include "systime.h"
#include "radio.h"
#include "radio_hooks.h"
#include "imbe.h"
#include "p25_frame.h"
#include "p25_phy.h"

#define WORK_MODE_PHY_CONTINUOUS 0x02
#define LAYER2_PHY_RECEIVE       0x40
#define TXRX_PHY_RECEIVE         0x41
#define TXRX_RESET               0x800000 // the receive timing reset (as hr_c7000.c's direct mode receive): the modem
                                          // waits for a sync again
#define SYS_PHY_RX               0x800
#define RX_RAM_INFO              0x30
#define P25_SYNC_H               0x805575F5 // the frame sync 0x5575F5FF77FF, 24 bits a register (Open25-DM32)
#define P25_SYNC_L               0x00FF77FF
#define SYS_SOFT_RSTN            (volatile uint32_t *)(MODEM_REG_BASE + 0x0000)
#define PHY_SOFT_RSTN            0x02

p25_phy_block_t p25_phy_buf[P25_PHY_BLOCKS];
volatile uint32_t p25_phy_count;

static volatile bool active;
static uint32_t limit;

// the modem's playback while the physical layer receives (dmr_sound.c send()); tunable over the cable
uint32_t p25_phy_work_mode = WORK_MODE_PHY_CONTINUOUS;

// the registers changed, to put back
static uint32_t saved_work_mode, saved_layer2, saved_txrx, saved_mask;
static uint32_t saved_sync[4];
static bool saved_p25_sync;

static volatile bool tx_active;
static volatile bool tx_timed; // the send timer started by this transmission's reset: its interrupts taken

bool p25_phy_active(void)
{
    return active || tx_active;
}

bool p25_phy_tx_active(void)
{
    return tx_active;
}

static void restore(void)
{
    *LAYER2_TXRX_CTRL = 0;
    *LAYER2_CONTROL = saved_layer2;
    *WORK_MODE = saved_work_mode;
    if (saved_p25_sync) {
        *RECV_MS_SYNC_H = saved_sync[0];
        *RECV_MS_SYNC_L = saved_sync[1];
        *RECV_BS_SYNC_H = saved_sync[2];
        *RECV_BS_SYNC_L = saved_sync[3];
    }
    *SYS_INTERP_MASK = saved_mask;
    *LAYER2_TXRX_CTRL = saved_txrx;
    active = false;
}

// The physical layer soft reset (SYS_SOFT_RSTN bit 1 low, then high; only status registers change): its timing from
// the start, as after power on
static void phy_soft_reset(void)
{
    uint32_t rst = *SYS_SOFT_RSTN;
    *SYS_SOFT_RSTN = rst & ~PHY_SOFT_RSTN;
    *SYS_SOFT_RSTN = rst | PHY_SOFT_RSTN;
}

// the registers saved, the physical layer receive on
static void setup(bool p25_sync)
{
    saved_work_mode = *WORK_MODE;
    saved_layer2 = *LAYER2_CONTROL;
    saved_txrx = *LAYER2_TXRX_CTRL;
    saved_mask = *SYS_INTERP_MASK;
    saved_p25_sync = p25_sync;
    saved_sync[0] = *RECV_MS_SYNC_H;
    saved_sync[1] = *RECV_MS_SYNC_L;
    saved_sync[2] = *RECV_BS_SYNC_H;
    saved_sync[3] = *RECV_BS_SYNC_L;

    active = true; // the DMR interrupt handlers stand aside from here (dmr.c)
    *LAYER2_TXRX_CTRL = 0;
    // Reset first: after a DMR transmission (the DMR engine's own send) the physical layer found no sync at all, every
    // P25 call missed until a P25 or NXDN transmission reset it (measured 2026-11-18: 0 in 5 seconds heard, three
    // calls of three, each time; with this reset, as before the DMR transmission)
    phy_soft_reset();
    *WORK_MODE = WORK_MODE_PHY_CONTINUOUS;
    *LAYER2_CONTROL = LAYER2_PHY_RECEIVE;
    if (saved_p25_sync) {
        *RECV_MS_SYNC_H = P25_SYNC_H;
        *RECV_MS_SYNC_L = P25_SYNC_L;
        *RECV_BS_SYNC_H = P25_SYNC_H;
        *RECV_BS_SYNC_L = P25_SYNC_L;
    }
    *SYS_INTERP_MASK = saved_mask | SYS_PHY_RX; // a set bit enables the interrupt
    *LAYER2_TXRX_CTRL = TXRX_RESET;
    *LAYER2_TXRX_CTRL = TXRX_PHY_RECEIVE;
}

int p25_phy_capture(int p25_sync, int blocks)
{
    if (active || tx_active) {
        return -1;
    }
    limit = (blocks > 0 && blocks <= P25_PHY_BLOCKS) ? (uint32_t)blocks : P25_PHY_BLOCKS;
    p25_phy_count = 0;
    memset(p25_phy_buf, 0, sizeof(p25_phy_buf));
    setup(p25_sync != 0);
    return 0;
}

/* ---- NXDN experiments: the HR_C7000's FM receive recording (nxdn/README.md) ----
   In FM mode (WORK_MODE bit 7) the modem keeps what it receives on its AF input (the FD6818's flat discriminator
   output while the FD6818 has the DMR settings) in RX RAM 0x160004E0 .. 0x160008DF, two halves of 256 samples (16 bit,
   8 kHz, 32 ms); FM_ADDR_SW says which half the CPU may read. Busy-waits over the cable: each change of FM_ADDR_SW
   copies the half it names into p25_phy_buf (as bytes) and logs the value. Returns the halves copied. */
#define NXDN_AF_RAM      ((const volatile uint8_t *)0x160004E0)
#define NXDN_FM_ADDR_SW  (*(volatile uint32_t *)(MODEM_REG_BASE + 0x056C))
#define NXDN_FM_BW       (*(volatile uint32_t *)(MODEM_REG_BASE + 0x0500))
uint8_t nxdn_af_sw_log[64];
volatile uint32_t nxdn_af_settle_ms = 600; // waited after the switch to FM before recording
volatile uint32_t nxdn_af_rewrites; // how often WORK_MODE / FM_BANDWIDTH were found changed during the last capture

int nxdn_af_capture(int halves, uint32_t fm_bandwidth, int work_mode)
{
    uint8_t *out = (uint8_t *)p25_phy_buf;
    int max = (int)(sizeof(p25_phy_buf) / 512);

    if (active || tx_active) {
        return -1;
    }
    if ((halves <= 0) || (halves > max)) {
        halves = max;
    }
    if (halves > (int)sizeof(nxdn_af_sw_log)) {
        halves = sizeof(nxdn_af_sw_log);
    }
    limit = 0;              // p25_phy_isr() records nothing meanwhile
    p25_phy_count = 0;
    active = true;          // the DMR interrupt handlers stand aside
    uint32_t saved_wm = *WORK_MODE;
    uint32_t saved_bw = NXDN_FM_BW;
    uint32_t saved_phy_wm = p25_phy_work_mode;
    p25_phy_work_mode = (uint32_t)work_mode; // dmr_sound.c send() keeps it (it sets this while active)
    *WORK_MODE = (uint32_t)work_mode;
    NXDN_FM_BW = fm_bandwidth;
    nxdn_af_rewrites = 0;
    // the FM path's DC blocking settles first after the switch (about 0.3 s from far off)
    uint32_t settle = systime_get_ms();
    while ((systime_get_ms() - settle) < nxdn_af_settle_ms) {
        if (*WORK_MODE != (uint32_t)work_mode) {
            *WORK_MODE = (uint32_t)work_mode;
        }
    }
    uint32_t last = NXDN_FM_ADDR_SW & 3;
    uint32_t start = systime_get_ms();
    int n = 0;
    while ((n < halves) && ((systime_get_ms() - start) < 4000)) {
        if ((*WORK_MODE != (uint32_t)work_mode) || (NXDN_FM_BW != fm_bandwidth)) { // something set them back
            *WORK_MODE = (uint32_t)work_mode;
            NXDN_FM_BW = fm_bandwidth;
            nxdn_af_rewrites++;
        }
        uint32_t sw = NXDN_FM_ADDR_SW & 3;
        if (sw != last) {
            const volatile uint8_t *src = NXDN_AF_RAM + ((sw == 2) ? 512 : 0);
            for (int i = 0; i < 512; i++) {
                out[(n * 512) + i] = src[i];
            }
            nxdn_af_sw_log[n] = (uint8_t)sw;
            n++;
            last = sw;
        }
    }
    *WORK_MODE = saved_wm;
    NXDN_FM_BW = saved_bw;
    p25_phy_work_mode = saved_phy_wm;
    active = false;
    p25_phy_count = (uint32_t)n;
    return n;
}

/* The software receivers (afrx.c): the modem in FM, recording all the time, the DMR handlers standing aside as for
   the physical layer receive. FM_BANDWIDTH 0x0F (AFREC_BW_FLAT): no band-pass, no de-emphasis; FM_DEV_COEF as for
   12.5 kHz FM.

   The recording at 38.4 kHz (2026-12-22: the rate divider 0x1100001C bits 26:16, 0x600 for 8 kHz, here 0x140; measured
   38409/s): two halves of 256 samples, 6.67 ms each, too short for the receivers' task, so the 1 ms tick reads it
   (afrec_tick(), the FreeRTOS tick hook): the samples written 2 ms before, the rest of a half once the modem switches.
   Into the receiver's ring (afrec_ring(), in its overlay) at one of three rates:
   - AFREC_19K2: each sample's high byte (the modem's RAM answers byte loads only, each ~0.6 us: the low byte below
     the noise of the digital modes), two in a row averaged (the digital receivers: DMR, P25, YSF, NXDN, D-STAR, M17,
     the mode identification);
   - AFREC_8K: the samples whole, resampled to 8 kHz by a polyphase low-pass (5 up, 24 down: 56 taps a phase, flat to
     3.3 kHz within 0.4 dB, -49 dB from 4.7 kHz; 0.73 ms late): the audio played (SSB, the APRS channel's FM), its
     level as the old 8 kHz recording's (measured: the same within 0.3 dB);
   - AFREC_38K4: the samples whole (TETRA).
   The samples' clock: afrec_edge() times the end of a half (spinning for it) against the input samples' count. */
#define NXDN_FM_WORK_MODE 0x80
#define NXDN_FM_DEV       (*(volatile uint32_t *)(MODEM_REG_BASE + 0x0504))
#define AFREC_RATE_REG    (*(volatile uint32_t *)(MODEM_REG_BASE + 0x001C))
#define AFREC_RATE_SHIFT  16
#define AFREC_RATE_MASK   (0x7FFu << AFREC_RATE_SHIFT)
#define AFREC_DIV         0x140u  // 8000 x 0x600 / 0x140 = 38400 Hz
#define SAMPLE_NS         26042u  // a sample
#define HALF_US           6667u   // 256 of them
#define MARGIN_US         2000u   // the samples written this long before read (the half switch seen up to 1 ms late)
#define RS_T              56      // the resampler's taps a phase
#define RS_LINE           64      // its history (a power of 2, at least RS_T), kept twice: no wrapping in the sums
static uint32_t nxdn_saved_wm, nxdn_saved_bw, nxdn_saved_dev, nxdn_saved_phy_wm, saved_rate;
static uint32_t nxdn_bw = AFREC_BW_FLAT; // the recording's FM_BANDWIDTH (afrec_start())
volatile uint32_t afrec_rewrites; // WORK_MODE / FM_BANDWIDTH found changed and put back
static volatile bool rec_on;       // the tick reads the recording
static uint8_t rate;               // AFREC_19K2 ...
static int16_t *volatile ring;     // the receiver's (in its overlay: given once it is claimed, afrec_ring())
static uint32_t ring_n;            // a power of 2
static volatile uint32_t ring_w, ring_r; // written (afrec_tick()) and read (afrec_read()) samples, free running
static uint32_t seen_sw, seen_us;  // FM_ADDR_SW last seen by the tick, when its change was seen
static uint32_t changes;           // changes seen since the ring was given (samples taken from the second on)
static int pos;                    // samples of the half being written taken already
static volatile uint64_t in_n;     // samples taken since the ring was given (the input's, 38.4 kHz)
static uint32_t halves_done, halves_read;
#define NONE (-129)
static int32_t first = NONE;       // AFREC_19K2: the first of a pair (its high byte)
static int16_t rs_line[2 * RS_LINE]; // AFREC_8K: the history, rs_line[at + RS_LINE - k] the sample k before the last
static uint32_t rs_at;             // the last's place
static uint32_t rs_next;           // samples to take until the next output
static uint8_t rs_phase;           // its phase (fifths of a sample)
volatile uint32_t afrec_stats[6];  // halves, samples lost (the ring full), halves lost (the tick late), the tick's max
                                   // us, its us in all, samples taken

// the resampler's taps: phase k's tap j on the sample j before (remez, 280 taps at 192 kHz, x 5), Q15
static const int16_t RS_TAPS[5][RS_T] = {
    {-174, 24, 78, 156, 234, 277, 253, 147, -25, -215, -351, -368, -229, 44, 366, 612, 655, 422, -64, -669, -1167, -1308, -897, 131, 1668, 3441, 5077, 6202, 6549, 6033, 4780, 3085, 1331, -121, -1029, -1320, -1088, -548, 48, 491, 668, 576, 304, -18, -269, -377, -332, -178, 13, 174, 264, 272, 220, 140, 65, 17},
    {6, 32, 93, 173, 246, 278, 238, 117, -64, -249, -366, -353, -183, 108, 426, 641, 632, 342, -182, -785, -1231, -1275, -740, 404, 2015, 3792, 5354, 6340, 6514, 5834, 4464, 2726, 1007, -351, -1136, -1309, -997, -426, 154, 550, 669, 532, 239, -77, -303, -379, -308, -141, 49, 199, 272, 266, 205, 124, 53, 12},
    {8, 42, 108, 189, 257, 276, 220, 84, -102, -280, -375, -331, -132, 174, 482, 660, 596, 253, -303, -895, -1279, -1218, -558, 697, 2369, 4134, 5607, 6444, 6444, 5607, 4134, 2369, 697, -558, -1218, -1279, -895, -303, 253, 596, 660, 482, 174, -132, -331, -375, -280, -102, 84, 220, 276, 257, 189, 108, 42, 8},
    {12, 53, 124, 205, 266, 272, 199, 49, -141, -308, -379, -303, -77, 239, 532, 669, 550, 154, -426, -997, -1309, -1136, -351, 1007, 2726, 4464, 5834, 6514, 6340, 5354, 3792, 2015, 404, -740, -1275, -1231, -785, -182, 342, 632, 641, 426, 108, -183, -353, -366, -249, -64, 117, 238, 278, 246, 173, 93, 32, 6},
    {17, 65, 140, 220, 272, 264, 174, 13, -178, -332, -377, -269, -18, 304, 576, 668, 491, 48, -548, -1088, -1320, -1029, -121, 1331, 3085, 4780, 6033, 6549, 6202, 5077, 3441, 1668, 131, -897, -1308, -1167, -669, -64, 422, 655, 612, 366, 44, -229, -368, -351, -215, -25, 147, 253, 277, 234, 156, 78, 24, -174},
};

bool afrec_start(uint32_t bw, uint8_t r)
{
    if (active || tx_active) {
        return false;
    }
    nxdn_saved_wm = *WORK_MODE;
    nxdn_saved_bw = NXDN_FM_BW;
    nxdn_saved_dev = NXDN_FM_DEV;
    nxdn_saved_phy_wm = p25_phy_work_mode;
    active = true; // the DMR interrupt handlers stand aside from here (dmr.c)
    p25_phy_work_mode = NXDN_FM_WORK_MODE; // dmr_sound.c send() keeps it
    *WORK_MODE = NXDN_FM_WORK_MODE;
    nxdn_bw = bw;
    NXDN_FM_BW = bw;
    NXDN_FM_DEV = 0x40A25;
    saved_rate = AFREC_RATE_REG;
    AFREC_RATE_REG = (saved_rate & ~AFREC_RATE_MASK) | (AFREC_DIV << AFREC_RATE_SHIFT);
    uint32_t psr = irq_save();
    rate = r;
    ring = NULL;
    rec_on = true;
    irq_restore(psr);
    return true;
}

void afrec_ring(int16_t *r, uint32_t n)
{
    uint32_t psr = irq_save();
    ring_n = n;
    ring_w = ring_r = 0;
    seen_sw = NXDN_FM_ADDR_SW & 3;
    changes = 0;
    pos = 0;
    in_n = 0;
    first = NONE;
    memset(rs_line, 0, sizeof(rs_line));
    rs_at = 0;
    rs_next = 1; // output 0 at sample 0 (phase 0)
    rs_phase = 0;
    halves_done = halves_read = 0;
    ring = r;
    irq_restore(psr);
}

static inline void RAM_CODE put(int16_t *rg, uint32_t *w, int32_t v)
{
    if ((*w - ring_r) < ring_n) {
        rg[*w & (ring_n - 1)] = (int16_t)v;
        (*w)++;
    } else {
        afrec_stats[1]++;
    }
}

// AFREC_8K: one sample in; an output each 4.8 (n0 = floor(24 m / 5), its phase 24 m mod 5: the next 4 later at phase
// + 4, or 5 later at phase - 1). From the flash (its cache): from the RAM it took twice as long (the CPU fetching its
// instructions and the data from the same RAM)
static void __attribute__((noinline)) rs_in(int16_t *rg, uint32_t *w, int32_t x)
{
    uint32_t at = (rs_at + 1) & (RS_LINE - 1);
    rs_at = at;
    rs_line[at] = (int16_t)x;
    rs_line[at + RS_LINE] = (int16_t)x;
    if (--rs_next) {
        return;
    }
    const int16_t *h = RS_TAPS[rs_phase];
    const int16_t *l = &rs_line[at + RS_LINE];
    int32_t acc = 1 << 14;
    for (int j = 0; j < RS_T; j += 4) { // 4 at a time: the loop's own instructions were half its time
        acc += h[j] * l[-j] + h[j + 1] * l[-j - 1] + h[j + 2] * l[-j - 2] + h[j + 3] * l[-j - 3];
    }
    put(rg, w, acc >> 15);
    if (rs_phase == 0) {
        rs_phase = 4;
        rs_next = 4;
    } else {
        rs_phase--;
        rs_next = 5;
    }
}

// the modem's half at src, samples from .. to into the ring
static void RAM_CODE take(const volatile uint8_t *src, int from, int to)
{
    int16_t *rg = ring;
    uint32_t w = ring_w;
    if (rate == AFREC_19K2) {
        int32_t f = first;
        for (int i = from; i < to; i++) {
            int32_t hi = (int8_t)src[2 * i];
            if (f == NONE) {
                f = hi;
                continue;
            }
            put(rg, &w, (f + hi) << 7);
            f = NONE;
        }
        first = f;
    } else if (rate == AFREC_8K) {
        for (int i = from; i < to; i++) {
            rs_in(rg, &w, (int16_t)((src[2 * i] << 8) | src[2 * i + 1]));
        }
    } else {
        for (int i = from; i < to; i++) {
            put(rg, &w, (int16_t)((src[2 * i] << 8) | src[2 * i + 1]));
        }
    }
    ring_w = w;
    in_n += (uint32_t)(to - from);
    afrec_stats[5] += (uint32_t)(to - from);
}

void RAM_CODE afrec_tick(void)
{
    if (!rec_on || !ring) {
        return;
    }
    uint32_t t0 = systime_get_us();
    uint32_t sw = NXDN_FM_ADDR_SW & 3;
    if (sw != seen_sw) { // a half finished: the rest of it
        if (changes >= 2) {
            if ((t0 - seen_us) > (HALF_US + HALF_US / 2)) {
                afrec_stats[2]++; // a change missed: the half seen is not the one taken in parts
            } else {
                take(NXDN_AF_RAM + ((sw == 2) ? 512 : 0), pos, 256);
                halves_done++;
                afrec_stats[0]++;
            }
        }
        seen_sw = sw;
        seen_us = t0;
        pos = 0;
        if (changes < 2) {
            changes++;
        }
    } else if (changes >= 2) { // the half being written: the samples written MARGIN_US before
        uint32_t since = t0 - seen_us;
        if (since > MARGIN_US) {
            int avail = (int)(((since - MARGIN_US) * 1000u) / SAMPLE_NS);
            avail = (avail > 256) ? 256 : avail;
            if (avail > pos) {
                take(NXDN_AF_RAM + ((sw == 2) ? 0 : 512), pos, avail);
                pos = avail;
            }
        }
    }
    uint32_t took = systime_get_us() - t0;
    afrec_stats[4] += took;
    if (took > afrec_stats[3]) {
        afrec_stats[3] = took;
    }
}

int afrec_read(int16_t out[256], bool *half_end)
{
    *half_end = false;
    if ((*WORK_MODE != NXDN_FM_WORK_MODE) || (NXDN_FM_BW != nxdn_bw)) { // something set them back
        *WORK_MODE = NXDN_FM_WORK_MODE;
        NXDN_FM_BW = nxdn_bw;
        afrec_rewrites++;
    }
    int16_t *rg = ring;
    if (!rg) {
        return 0;
    }
    uint32_t r = ring_r;
    uint32_t n = ring_w - r;
    n = (n > 256) ? 256 : n;
    for (uint32_t i = 0; i < n; i++) {
        out[i] = rg[(r + i) & (ring_n - 1)];
    }
    ring_r = r + n;
    if (n && (halves_read != halves_done)) {
        halves_read++;
        *half_end = true;
    }
    return (int)n;
}

bool afrec_edge(uint32_t *us, uint64_t *in_end)
{
    if (!rec_on || !ring || (changes < 2)) {
        return false;
    }
    uint32_t psr = irq_save();
    uint32_t sw = NXDN_FM_ADDR_SW & 3;
    bool fresh = (sw == seen_sw); // the tick has seen the last switch: its count is the half being written's start
    uint64_t end = in_n - (uint32_t)pos + 256u;
    irq_restore(psr);
    if (!fresh) {
        return false;
    }
    uint32_t t0 = systime_get_us();
    while ((NXDN_FM_ADDR_SW & 3) == sw) {
        if ((systime_get_us() - t0) > 1500u) {
            return false;
        }
    }
    *us = systime_get_us();
    *in_end = end;
    return true;
}

uint32_t afrec_edge_due_us(void)
{
    return seen_us + HALF_US;
}

int64_t afrec_in_q4(int64_t out_q4)
{
    // the output sample's end in the input's samples: as the modem's half ends with its last sample's end
    switch (rate) {
    case AFREC_19K2: // a pair's second
        return 2 * out_q4 + 16;
    case AFREC_8K: // the resampler's output m at input 24 m / 5, its delay (5 x 56 - 1) / 10 = 27.9 samples
        return (out_q4 * 24) / 5 - (279 * 16) / 10 + 16;
    default:
        return out_q4 + 16;
    }
}

void afrec_stop(void)
{
    if (!active) {
        return;
    }
    uint32_t psr = irq_save();
    rec_on = false;
    ring = NULL;
    irq_restore(psr);
    AFREC_RATE_REG = saved_rate;
    *WORK_MODE = nxdn_saved_wm;
    NXDN_FM_BW = nxdn_saved_bw;
    NXDN_FM_DEV = nxdn_saved_dev;
    p25_phy_work_mode = nxdn_saved_phy_wm;
    active = false;
}

void p25_phy_stop(void)
{
    if (active) {
        restore();
    }
}

void RAM_CODE p25_phy_isr(void)
{
    uint32_t list = *SYS_INTERP_LIST;
    if ((list & SYS_PHY_RX) && (p25_phy_count < limit)) {
        p25_phy_block_t *b = &p25_phy_buf[p25_phy_count];
        b->us = systime_get_us();
        b->type = *RX_TYPE_INFO;
        b->sys = list;
        for (int i = 0; i < P25_PHY_BLOCK_BYTES; i++) {
            b->data[i] = *(MODEM_RX_RAM + RX_RAM_INFO + i);
        }
        p25_phy_count++;
    }
}

// The receive RAM read again at the receive timeslot interrupt, into the last block; the capture ends there once full
// (the last block got its second read too)
void RAM_CODE p25_phy_rx_slot_isr(void)
{
    if (!active || (p25_phy_count == 0)) {
        return;
    }
    p25_phy_block_t *b = &p25_phy_buf[p25_phy_count - 1];
    if (b->us2 == 0) {
        b->us2 = systime_get_us();
        for (int i = 0; i < P25_PHY_BLOCK_BYTES; i++) {
            b->data2[i] = *(MODEM_RX_RAM + RX_RAM_INFO + i);
        }
    }
    if (p25_phy_count >= limit) {
        restore();
    }
}

/* ---- physical layer transmit ----

   The modem sends its send RAM's two 36-byte halves (SEND_DATA0 at 0x00, SEND_DATA1 at 0x24, Table 46) in turn, 30 ms
   each, reading a half as it goes out. Measured (2026-11-12, docs/p25.md, tools/debug/p25_txcheck.py; the steps in the
   OpenDM32 notes of the ai-project-context repository):
   - the reading runs on a timer of the modem's own: started by the first send enable after power on and never stopped,
     not by later enables, not by LAYER2_TXRX_CTRL's resets, not by WORK_MODE / LAYER2_CONTROL. The transmit timeslot
     interrupt (and phy_rdy, the PCM interrupts) start at the enable: where the reading was at the interrupt, and which
     half, came from how long ago the first transmission was (the timer +15 ppm against systime);
   - the physical layer soft reset (SYS_SOFT_RSTN bit 1 low, then high; only status registers change) starts that timer
     again: every transmission is then as the first, the transmit interrupt 10 dibits into half 0 at the even interrupts;
   - so at interrupt n the half being read is n & 1, and the next block goes into the other one, (n + 1) & 1, which
     starts some 28 ms later. Written into the half being read, a block went out with its first dibits from two blocks
     before (the interrupt comes after the modem has read them), or at another reading place with its tail from two
     blocks later: the frame syncs (dibits 108 .. 131 of a block here) gone, nothing received at all.
   This interrupt calls no FreeRTOS function: a task notification from it broke the RF task (no transmission until a
   restart). */

#define LAYER2_PHY_SEND   0x82 // txen, the transmit timeslot established actively (Table 48)
#define TXRX_PHY_SEND     0x81 // send, autotest: the modem keeps sending its halves in turn
#define TX_NAC            0x293
#define TX_MAX_MS         20000
#define TX_FIFO           4096 // dibits: the sender keeps an LDU or more ahead of the interrupt
#define TX_BLOCK_DIBITS   (P25_PHY_BLOCK_BYTES * 4)
#define TX_UNDERRUN_STOP  10
#define TX_RF_SETUP_MS    30   // radio_phy_tx(): the set up and the PA ramp, then the modem
#define TX_AT_MAX_US      200000 // p25_phy_tx_begin_at(): the furthest ahead (dmr_soft.c rmo_plan(): under 100 ms)
#define LAYER2_STATUS_REG (volatile uint32_t *)(MODEM_REG_BASE + 0x041C)

volatile uint32_t p25_phy_tx_state;
volatile uint32_t p25_phy_tx_blocks;
volatile uint32_t p25_phy_tx_underrun;
volatile uint32_t p25_phy_tx_xor; // each dibit sent XOR this: 2 turns the symbols over (+3 <-> -3, +1 <-> -1), a test
volatile uint32_t p25_phy_tx_isr_n = UINT32_MAX, p25_phy_tx_isr_us, p25_phy_tx_isr_next;
volatile uint32_t p25_phy_tx_isr_first[4]; // the first interrupts' times (tests)

// the transmit log (tools/debug/p25_txlog.py): the begin, the interrupts, the end
p25_phy_txlog_t p25_phy_txlog[P25_PHY_TXLOG];
volatile uint32_t p25_phy_txlog_n;

static void RAM_CODE txlog(uint8_t event, uint32_t arg)
{
    uint32_t i = p25_phy_txlog_n;
    if (i < P25_PHY_TXLOG) {
        p25_phy_txlog_t *e = &p25_phy_txlog[i];
        e->us = systime_get_us();
        e->status = *LAYER2_STATUS_REG;
        e->sloton = *LAYER2_SLOTON;
        e->event = event;
        e->arg = (uint16_t)arg;
        p25_phy_txlog_n = i + 1;
    }
}

static uint8_t fifo[TX_FIFO];
static volatile uint32_t fifo_in, fifo_out; // dibit counts, wrapping
static uint32_t saved_tx_work_mode, saved_tx_layer2, saved_tx_txrx;

uint32_t p25_phy_tx_level(void)
{
    return fifo_in - fifo_out;
}

uint32_t p25_phy_tx_room(void)
{
    return TX_FIFO - (fifo_in - fifo_out);
}

void p25_phy_tx_put(const uint8_t *d, int n)
{
    for (int i = 0; i < n; i++) {
        fifo[(fifo_in + (uint32_t)i) % TX_FIFO] = d[i];
    }
    fifo_in += (uint32_t)n;
}

// zeros up to a whole block: the interrupt takes whole blocks only, the end of the last data unit (the TDU) would
// stay in the FIFO, zeros sent in its place
void p25_phy_tx_pad(void)
{
    uint32_t rest = (fifo_in - fifo_out) % TX_BLOCK_DIBITS;
    if (rest) {
        for (uint32_t i = rest; i < TX_BLOCK_DIBITS; i++) {
            fifo[fifo_in % TX_FIFO] = 0;
            fifo_in++;
        }
    }
}

// the next 144 dibits as 36 bytes; zeros (and an underrun) if the stream isn't there; true: data
static bool RAM_CODE next_block(uint8_t *out)
{
    bool have = p25_phy_tx_level() >= TX_BLOCK_DIBITS;
    for (int i = 0; i < P25_PHY_BLOCK_BYTES; i++) {
        uint8_t b = 0;
        for (int k = 0; k < 4; k++) {
            b = (uint8_t)((b << 2) | ((have ? fifo[(fifo_out + (uint32_t)(i * 4 + k)) % TX_FIFO] : 0) ^ (p25_phy_tx_xor & 3)));
        }
        out[i] = b;
    }
    if (have) {
        fifo_out += TX_BLOCK_DIBITS;
    } else {
        p25_phy_tx_underrun++;
    }
    return have;
}

static void RAM_CODE write_half(int half, const uint8_t *b)
{
    for (int i = 0; i < P25_PHY_BLOCK_BYTES; i++) {
        *(MODEM_TX_RAM + half * P25_PHY_BLOCK_BYTES + i) = b[i];
    }
}

// the transmit timeslot interrupt (dmr.c timeslot_tx_isr()): half n & 1 is being sent, the next block into the other
void RAM_CODE p25_phy_tx_isr(void)
{
    // Before the reset the timer is the last transmission's (a repeater's wake-up just before: its interrupts came
    // during the set up, 1 or 2 of them, 2026-11-24): taking them took the FIFO's first blocks and moved the count,
    // an odd number of them the bursts and the PA gate into the other timeslot
    if (!tx_timed) {
        return;
    }
    uint8_t b[P25_PHY_BLOCK_BYTES];
    uint32_t n = p25_phy_tx_blocks++;
    uint32_t now = systime_get_us();

    txlog(1, n);
    bool have = next_block(b);
    write_half((int)((n + 1) & 1), b);
    p25_phy_tx_isr_us = now;
    if (n < 4) {
        p25_phy_tx_isr_first[n] = now;
    }
    p25_phy_tx_isr_next = have;
    p25_phy_tx_isr_n = n;
}

void p25_phy_tx_reset(void)
{
    p25_phy_tx_isr_n = UINT32_MAX;
    fifo_in = fifo_out = 0;
    p25_phy_tx_blocks = p25_phy_tx_underrun = 0;
}

volatile uint32_t p25_phy_tx_reset_us;

int p25_phy_tx_begin(bool low_power)
{
    return p25_phy_tx_begin_at(low_power, 0);
}

int p25_phy_tx_begin_at(bool low_power, uint32_t at)
{
    if (active || tx_active) {
        return -1;
    }
    if (at && ((int32_t)(at - systime_get_us()) > TX_AT_MAX_US)) { // a clock gone wrong: not keyed to wait for it
        return -1;
    }
    p25_phy_txlog_n = 0;
    txlog(0, 0);
    tx_active = true; // the DMR engine stands aside (dmr.c)
    radio_phy_tx(true, low_power);
    vTaskDelay(pdMS_TO_TICKS(TX_RF_SETUP_MS));
    saved_tx_work_mode = *WORK_MODE;
    saved_tx_layer2 = *LAYER2_CONTROL;
    saved_tx_txrx = *LAYER2_TXRX_CTRL;
    *LAYER2_TXRX_CTRL = 0;
    uint8_t b[P25_PHY_BLOCK_BYTES];
    next_block(b); // the first block in both halves: half 0 goes first, half 1 is written at the first interrupt
    if (at) { // asleep until ~1.2 ms before, the rest busy (interrupts on: an interrupt just then delays it some us)
        while ((int32_t)(at - systime_get_us()) > 1200) {
            vTaskDelay(1);
        }
        while ((int32_t)(at - systime_get_us()) > 0) {
        }
    }
    taskENTER_CRITICAL();
    phy_soft_reset(); // the modem's send timing from the start (above)
    p25_phy_tx_reset_us = systime_get_us();
    p25_phy_tx_blocks = 0;
    p25_phy_tx_isr_n = UINT32_MAX;
    tx_timed = true;
    *WORK_MODE = WORK_MODE_PHY_CONTINUOUS;
    *LAYER2_CONTROL = LAYER2_PHY_SEND;
    write_half(0, b);
    write_half(1, b);
    *LAYER2_TXRX_CTRL = TXRX_PHY_SEND;
    taskEXIT_CRITICAL();
    p25_phy_tx_state = 2;
    txlog(0, 1);
    return 0;
}

void p25_phy_tx_end(void)
{
    if (!tx_active) {
        return;
    }
    txlog(0, 2);
    *LAYER2_TXRX_CTRL = 0;
    // The physical layer reset again: else the modulator keeps its last output after the send, and the next signal
    // received (one call, whatever its length) came with every level a step up, +1 taken as +3 (~10 % of the symbols
    // wrong; measured 2026-11-12: 6 calls in 8 without it, none in 10 with it)
    phy_soft_reset();
    *LAYER2_CONTROL = saved_tx_layer2;
    *WORK_MODE = saved_tx_work_mode;
    *LAYER2_TXRX_CTRL = saved_tx_txrx;
    radio_phy_tx(false, false);
    vTaskDelay(pdMS_TO_TICKS(TX_RF_SETUP_MS));
    tx_active = false;
    tx_timed = false;
    p25_phy_tx_state = (p25_phy_tx_underrun >= TX_UNDERRUN_STOP) ? 4 : 3;
}

/* ---- the transmit test (tools/debug/p25_phy.py txtest) ---- */

static StaticTask_t tx_tcb;
static StackType_t tx_stack[512];
static TaskHandle_t tx_task;
static uint32_t tx_delay_ms, tx_ms;
static uint8_t unit[P25_FRAME_MAX];

void p25_phy_tx_frame(uint32_t n, uint8_t u88[88])
{
    uint32_t x = 0x25u + n * 0x9E3779B9u;
    for (int i = 0; i < 88; i++) {
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        u88[i] = (uint8_t)(x & 1);
    }
}

// the next data unit of the test call into the FIFO: k counts the LDUs
static void add_ldu(uint32_t k)
{
    uint8_t imbe[9][18];
    p25_lc lc;
    p25_es es;

    for (int f = 0; f < 9; f++) {
        uint8_t u[88];
        p25_phy_tx_frame(k * 9 + (uint32_t)f, u);
        imbe_encode_frame(u, imbe[f]);
    }
    memset(&lc, 0, sizeof(lc));
    lc.lco = 0x00;
    lc.tgid = 1;
    lc.src = 1234567;
    p25_lc_pack(&lc);
    memset(&es, 0, sizeof(es));
    es.algid = P25_ALGID_CLEAR;
    uint8_t lsd[2] = {(uint8_t)k, (uint8_t)(k >> 8)};
    int n = p25_tx_ldu(unit, TX_NAC, (k & 1) ? P25_DUID_LDU2 : P25_DUID_LDU1, (const uint8_t(*)[18])imbe, &lc, &es,
                       lsd, 2);
    p25_phy_tx_put(unit, n);
}

// The loop mode of the test (write_mode 1): these dibits (written over the cable, e.g. NXDN96 frames from
// nxdn/py) sent again and again instead of the P25 call
uint8_t p25_phy_tx_loop[P25_PHY_TX_LOOP];
volatile uint32_t p25_phy_tx_loop_len;
static bool tx_loop_mode;

static void tx_loop(void)
{
    TickType_t start = xTaskGetTickCount();
    uint32_t n = (p25_phy_tx_loop_len > P25_PHY_TX_LOOP) ? P25_PHY_TX_LOOP : p25_phy_tx_loop_len;

    p25_phy_tx_reset();
    if (n == 0) {
        p25_phy_tx_state = 5;
        return;
    }
    while (p25_phy_tx_room() > n) {
        p25_phy_tx_put(p25_phy_tx_loop, (int)n);
    }
    if (p25_phy_tx_begin(true) != 0) {
        p25_phy_tx_state = 5;
        return;
    }
    while ((xTaskGetTickCount() - start) < pdMS_TO_TICKS(tx_ms)) {
        while (p25_phy_tx_room() > n) {
            p25_phy_tx_put(p25_phy_tx_loop, (int)n);
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    p25_phy_tx_pad();
    while (p25_phy_tx_level() >= TX_BLOCK_DIBITS) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    vTaskDelay(pdMS_TO_TICKS(60));
    p25_phy_tx_end();
}

static void tx_task_main(void *arg)
{
    (void)arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        p25_phy_tx_state = 1;
        vTaskDelay(pdMS_TO_TICKS(tx_delay_ms));
        if (tx_loop_mode) {
            tx_loop();
            continue;
        }

        p25_es es;
        memset(&es, 0, sizeof(es));
        es.algid = P25_ALGID_CLEAR;
        p25_phy_tx_reset();
        p25_phy_tx_put(unit, p25_tx_hdu(unit, TX_NAC, &es, 0, 1, 2));
        uint32_t k = 0;
        add_ldu(k++);
        add_ldu(k++);
        if (p25_phy_tx_begin(true) != 0) {
            p25_phy_tx_state = 5;
            continue;
        }
        TickType_t start = xTaskGetTickCount();
        bool ended = false;
        while (p25_phy_tx_underrun < TX_UNDERRUN_STOP) {
            if (!ended && (xTaskGetTickCount() - start) >= pdMS_TO_TICKS(tx_ms)) {
                if (k & 1) {
                    add_ldu(k++); // end on an LDU2
                }
                p25_phy_tx_put(unit, p25_tx_tdu(unit, TX_NAC, 2));
                p25_phy_tx_pad();
                ended = true;
            }
            if (!ended && p25_phy_tx_room() > P25_FRAME_MAX) {
                add_ldu(k++);
                continue;
            }
            if (ended && p25_phy_tx_level() < TX_BLOCK_DIBITS) {
                vTaskDelay(pdMS_TO_TICKS(60)); // the last blocks out of the modem
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(5));
        }
        p25_phy_tx_end();
    }
}

int p25_phy_tx_test(int delay_ms, int ms, int write_mode)
{
    if (active || tx_active || (p25_phy_tx_state == 1) || (p25_phy_tx_state == 2)) {
        return -1;
    }
    tx_delay_ms = (delay_ms > 0) ? (uint32_t)delay_ms : 0;
    tx_ms = (ms > 0 && ms <= TX_MAX_MS) ? (uint32_t)ms : TX_MAX_MS;
    tx_loop_mode = (write_mode == 1); // 1: p25_phy_tx_loop again and again (the halves are written one way anyway)
    if (!tx_task) {
        tx_task = xTaskCreateStatic(tx_task_main, "p25tx", sizeof(tx_stack) / sizeof(tx_stack[0]), NULL,
                                    tskIDLE_PRIORITY + 2, tx_stack, &tx_tcb);
    }
    p25_phy_tx_state = 1;
    xTaskNotifyGive(tx_task);
    return 0;
}
