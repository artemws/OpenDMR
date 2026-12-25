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

// TETRA downlink receive (#669), from the FM discriminator recorded at 38.4 kHz (p25_phy.c AFREC_38K4): pi/4-DQPSK
// at 18000 symbols/s demodulated from the discriminator's samples (their sum over a symbol is its phase change), the
// continuous downlink's bursts followed, the BSCH (SYNC PDU) and SCH/HD blocks (SYSINFO PDU on the BNCH) decoded, the
// other signalling blocks (SCH/F, SCH/HD, STCH) and the full slot speech (TCH/S, tetra_codec.c) given above it.
// Written from ETSI EN 300 392-2 V3.8.1 (clauses 5, 8, 9, 18, 21). No OS, no hardware: also built on the PC
// (tetra/c). Receive only.
#ifndef TETRA_PHY_H
#define TETRA_PHY_H

#include <stdbool.h>
#include <stdint.h>

#define TETRA_RING 2048 // samples kept (a power of 2; a burst is 544)
#define TETRA_EQ   5    // the equaliser's taps (the phase changes one sample apart), and a constant

// what the cell broadcasts (SYNC, SYSINFO) and the receiver's state, as last decoded
typedef struct {
    bool sync_valid;         // a SYNC PDU decoded (its CRC good)
    uint8_t system_code, colour_code, sharing_mode;
    uint16_t mcc, mnc;
    bool sysinfo_valid;      // a SYSINFO PDU decoded
    uint16_t main_carrier;   // 25 kHz steps above the band's base
    uint8_t band, offset, duplex, reverse;
    uint16_t location_area;
    uint16_t subscriber_class, bs_service; // BS service details: 12 bits
    uint8_t rxlev_access_min, ms_txpwr_max;
    bool hyperframe_valid;
    uint16_t hyperframe;
} tetra_cell;

typedef struct {
    uint32_t bursts;       // followed while locked
    uint32_t sync_bursts;  // synchronization bursts seen (their training sequence)
    uint32_t sync_ok;      // ... whose BSCH decoded
    uint32_t sysinfo_ok;   // SYSINFO PDUs decoded
    uint32_t schhd_ok;     // SCH/HD blocks decoded (any PDU)
    uint32_t schhd_bad;    // ... tried, CRC wrong
    uint32_t hunts;        // acquisitions (a synchronization burst found while hunting)
    uint32_t lost;         // locks lost
    uint32_t train_syms, train_errs; // the training sequences' symbols decided, wrong (the signal's quality)
    uint32_t schf_ok;      // SCH/F blocks decoded (full slot signalling)
    uint32_t speech_ok;    // full slot speech (TCH/S) decoded, its CRC good
    uint32_t speech_bad;   // ... tried, its CRC wrong
} tetra_stats;

// what the receiver gives above it (set after tetra_phy_init(); NULL: nothing): a signalling block's type-1 bits (its
// CRC good: SCH/F 268, SCH/HD and STCH 124), one bit a byte; a full slot's two speech frames (137 bits each, B1
// first), good: their CRC right
typedef void (*tetra_signal_fn)(void *ctx, const uint8_t *b, int n, uint8_t tn);
typedef void (*tetra_speech_fn)(void *ctx, uint8_t tn, const uint8_t *frame_a, const uint8_t *frame_b, bool good);

typedef struct {
    // the samples: their running sum (wraps), ring[n % TETRA_RING] after sample n
    uint32_t ring[TETRA_RING];
    uint32_t n;            // samples in so far
    uint32_t sum;
    uint32_t clock;        // the time in bursts (544 samples), locked or not (the calls' time-outs)
    uint16_t clock_part;   // ... and samples
    // the time line: in 1/15 of a sample (a symbol is 32, a burst 8160)
    bool locked;
    bool inverted;         // the discriminator's polarity (found hunting)
    uint32_t next;         // the next burst's start (hunting: the next start looked at)
    int misses;            // bursts in a row whose training was not found
    uint8_t tn, fn, mn;    // the next burst's timeslot (0 .. 3), frame (1 .. 18), multiframe (1 .. 60)
    bool tdma_known;       // the timeslot, frame and multiframe from a SYNC
    uint16_t since_sdb;    // the TDMA not known yet: bursts since the synchronization burst the hunt found
    // SYSINFO: the last synchronization bursts' SCH/HD soft bits (the same PDU each multiframe: combined)
    int8_t sysinfo_soft[2][216];
    // the equaliser: least squares over the bursts (forgetting), on the known symbols and the sure decisions; its
    // weights Q20 (tetra_phy.c)
    int64_t r[TETRA_EQ + 1][TETRA_EQ + 1], p[TETRA_EQ + 1];
    int32_t w[TETRA_EQ + 1];
    bool eq_valid;
    uint32_t e30;          // the extended colour code (MCC, MNC, colour code): the scrambling of all but the BSCH
    tetra_cell cell;
    tetra_stats stats;
    tetra_signal_fn on_signal;
    tetra_speech_fn on_speech;
    void *ctx;
    uint8_t speech_mask;   // the timeslots (bit tn) whose normal bursts are tried as speech ...
    bool speech_first;     // ... before SCH/F (the call's channel known from its set-up)
    uint8_t signal_mask;   // the timeslots (bit tn) whose normal bursts are tried as SCH/F (tetra_phy_init(): all)
    // the last burst's phase changes (Q8 of pi/4), for tests
    int16_t z[255];
} tetra_phy;

void tetra_phy_init(tetra_phy *p);
void tetra_phy_samples(tetra_phy *p, const int16_t *x, int n);

#endif
