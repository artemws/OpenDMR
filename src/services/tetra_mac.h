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

// TETRA downlink signalling, the calls (#669): the MAC PDUs of the signalling blocks tetra_phy.c decodes (SCH/F,
// SCH/HD, STCH), their LLC, MLE and CMCE PDUs, enough to follow a call: its group or individual address, who talks,
// its traffic channel (timeslots and carrier), whether it is encrypted. From ETSI EN 300 392-2 V3.8.1 (clauses 14, 18,
// 21, 22). No OS, no hardware: also built on the PC (tetra/c).
#ifndef TETRA_MAC_H
#define TETRA_MAC_H

#include <stdbool.h>
#include <stdint.h>

#define TETRA_CARRIER_SAME 0xFFFF // a call on the carrier received

typedef struct {
    bool active;          // a call followed
    bool encrypted;       // its signalling or its basic service says encrypted (its speech never played)
    bool setup_seen;      // its set-up (or connect) decoded: its channel known; else found by its speech alone
    uint16_t call_id;
    uint32_t called;      // the called address (a group's GSSI, or an individual's ISSI): the MAC address
    uint32_t talker;      // the transmitting party's SSI (0: not known)
    uint8_t tn_mask;      // its traffic channel's timeslots (bit tn, 0 .. 3)
    uint16_t carrier;     // its carrier (TETRA_CARRIER_SAME: the one received)
    uint32_t last_heard;  // when its speech or signalling was last seen (the caller's clock: bursts)
} tetra_call_t;

typedef struct {
    uint32_t pdus;        // MAC PDUs parsed
    uint32_t encrypted;   // ... with their TM-SDU encrypted
    uint32_t cmce;        // CMCE PDUs
    uint32_t setups;      // D-SETUP / D-CONNECT with a channel
    uint32_t releases;
} tetra_mac_stats;

typedef struct {
    uint8_t n;     // speech slots in a row
    uint32_t at;   // the last's time
    uint8_t a[137]; // the last's first frame
} tetra_late_t;

typedef struct {
    tetra_call_t call;
    uint16_t main_carrier;   // the cell's (SYSINFO; 0: not known)
    bool aie;                // the cell offers air interface encryption (SYSINFO): a call found by its speech alone
                             // could be encrypted, so never played
    bool aie_known;
    // a fragmented TM-SDU being put together (MAC-RESOURCE ... MAC-FRAG ... MAC-END)
    uint8_t frag[512];
    uint16_t frag_n;
    bool frag_on, frag_encrypted;
    uint32_t frag_addr;
    tetra_late_t late[4];    // late entry: speech outside a call, on each timeslot
    tetra_mac_stats stats;
} tetra_mac;

void tetra_mac_init(tetra_mac *m);
// The cell's SYSINFO: its main carrier and BS service details (12 bits)
void tetra_mac_cell(tetra_mac *m, uint16_t main_carrier, uint16_t bs_service);
// A signalling block's type-1 bits (CRC good: SCH/F 268, SCH/HD / STCH 124), one bit a byte; on timeslot tn; now:
// the caller's clock (bursts)
void tetra_mac_block(tetra_mac *m, const uint8_t *b, int n, uint8_t tn, uint32_t now);
// Speech decoded on timeslot tn (its CRC good; a: its first frame): the call it belongs to kept alive, or one found by
// its speech: 3 slots in a row on that timeslot (tried every third frame), each unlike the last (an idle channel repeats one block, which can pass
// the speech's 8-bit CRC every time)
void tetra_mac_speech(tetra_mac *m, uint8_t tn, const uint8_t a[137], uint32_t now);
// The timeslots whose normal bursts tetra_phy.c tries as speech in frame fn: the call's (none on another carrier), else
// (late entry) one of 2 - 4 a frame, in turn (each try a Viterbi)
uint8_t tetra_mac_traffic_mask(const tetra_mac *m, uint8_t fn);
// The timeslots whose normal bursts tetra_phy.c tries as SCH/F: the MCCH (timeslot 1), a call's (its FACCH); an idle
// traffic timeslot only as speech (late entry): fewer Viterbis
uint8_t tetra_mac_signal_mask(const tetra_mac *m);
// The call's speech may be decoded: a call on the carrier received, neither it (its set-up, its basic service) nor the
// cell (air interface encryption, from SYSINFO) encrypted. Encrypted speech is never decoded
bool tetra_mac_call_clear(const tetra_mac *m);
// Calls not heard for so long ended
void tetra_mac_tick(tetra_mac *m, uint32_t now, uint32_t timeout);

#endif
