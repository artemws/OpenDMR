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
 * OpenDMR, service: the P25 Phase 1 receiver and transmitter (docs/p25.md).
 *
 * Received in software (as NXDN, M17 and DMR, afrx.c): the modem records the discriminator (38.4 kHz, taken at
 * 19.2 kHz: p25_phy.c AFREC_19K2), p25_demod.c
 * demodulates the C4FM and gives the dibits on the air one by one to p25-core's receiver (sync, NID, status dibits,
 * data units); each IMBE frame of an LDU is decoded as soon as it is in, into the playback's queue of 20 ms frames
 * (voice_play.c, the prompt FIFO). Until 2026-11 the HR_C7000's physical layer received (its blocks of 144 dibits,
 * 112 dibits lost when it found a sync, a reset after each transmission: docs/p25.md).
 *
 * Transmit (transmit(), the PTT): the recording off, the mic's 20 ms frames through our IMBE encoder, an HDU, LDUs,
 * a TDU through the physical layer's transmit FIFO (p25_phy.c, 4800 symbols/s); then the recording again.
 */

#include <string.h>

#include "FreeRTOS.h"
#include "task.h"
#include "hw.h"
#include "hal.h"
#include "dmr_compat.h"
#include "modem.h"
#include "vocoder.h"
#include "radio.h"
#include "radio_hooks.h"
#include "imbe.h"
#include "imbe_fx.h"
#include "p25_frame.h"
#include "p25_trunking.h"
#include "p25_phy.h"
#include "p25_demod.h"
#include "p25_radio.h"
#include "p25_lockouts.h"
#include "codeplug.h"
#include "ui.h"
#include "last_heard.h"
#include "dmr_ids.h"
#include "voice_play.h"
#include "afrx.h"
#include "extra_options.h"

#define PCM_FRAMES     20 // 400 ms of decoded voice
#define PLAY_START     3  // frames queued before the playback starts: they come as their parts of the LDU are in, a
#define PLAY_START_MS  10 // frame about every 20 ms with the LDU's header between (the first of an LDU: kept this long)
#define CALL_TIMEOUT   400 // ms without an LDU: the call ended
#define P25_SERVICE_ENCRYPTED 0x40 // a grant's service options: an encrypted call
#define P25_GRANT_UPDATE      0x02 // GRP_V_CH_GRANT_UPDT: no service options
#define ENCRYPTED_GROUPS      8

volatile p25_radio_stats_t p25_radio_stats;

/* for tools/debug/p25_monitor.py and p25_txcheck.py: the last dibits received in blocks of 144 (type P25_TAP_AIR: in
   the order on the air), and the last calls */
#define P25_TAP_AIR 0x10
p25_tap_block_t p25_tap[P25_TAP_BLOCKS];
volatile uint32_t p25_tap_head; // blocks written, p25_tap[head % P25_TAP_BLOCKS] the next
p25_call_log_t p25_call_log[P25_CALL_LOG];
volatile uint32_t p25_call_log_head;
static p25_radio_stats_t call_start_stats;
static uint32_t call_start_ms;

/* the demodulator, the receiver, the decoder and the voice queue: in the P25 overlay (ckcpu.ld), claimed while the
   receiver runs (afrx.c) */
#define OVERLAY_BSS __attribute__((section(".p25_bss")))
static p25_demod dm OVERLAY_BSS;
static p25_rx rx OVERLAY_BSS;
static int ldu_voiced; // voice frames of the LDU coming in decoded already (receive())
static imbe_decoder dec OVERLAY_BSS;
static int16_t pcm[PCM_FRAMES][IMBE_N] OVERLAY_BSS;
static p25_band_plan band_plan OVERLAY_BSS;
static uint8_t tap_dibits[144];
static int tap_n;

static p25_call_t call;
static uint32_t control_frequency;
static volatile bool retune_reset;
static bool trunk_follow_enabled; // a P25 control channel (codeplug_channel_p25_trunk()), not scanning: follows grants
static bool following_call;
static p25_group_grant followed; // the grant followed: the call starts with its voice (call_begin()), not before
static uint32_t followed_freq;
static TickType_t followed_at;   // the grant followed, or (hanging) the call's end
static bool hanging;             // a followed call ended: on its voice channel extra_options_p25_hang_ms() (#498)
static volatile uint16_t drop_group; // p25_radio_drop_group(): the call followed ended by poll()
// p25_radio_hold() (#402): only this talk group's grants followed (0: none); kept while the receiver restarts on the
// same control channel (after a transmission), dropped on another one or without trunk following
static volatile uint16_t hold_group;
static uint16_t encrypted_groups[ENCRYPTED_GROUPS]; // talk groups last heard encrypted (note_encrypted())
static int encrypted_next;
static uint16_t rx_group[CODEPLUG_RX_GROUP_CONTACTS]; // followed too, with the selected talk group (load_rx_group())
static int rx_group_count;
static volatile TickType_t tsdu_at; // the last TSDU decoded with trunk following on
static volatile bool tsdu_heard;
static bool control_shown; // what the screens were told (poll())
static TickType_t last_ldu;
static volatile TickType_t heard_at; // a data unit with the channel's NAC decoded (p25_radio_heard_within())
static volatile uint16_t heard_nac;  // its NAC, shown for a channel set to any NAC (p25_radio_shown_nac()); 0: none yet
static volatile bool heard;
static void ev(uint16_t event, uint16_t arg);
static void note_encrypted(uint16_t group_id, bool encrypted);

/* transmit (transmit()): the encoder and the data unit being made, in the overlay */
static volatile uint16_t tx_nac = CODEPLUG_P25_NAC_DEFAULT; // p25_radio_set_target()
static volatile uint16_t tx_tgid = 1;
#define TX_NAC     tx_nac
#define TX_TGID    tx_tgid
#define TX_STATUS  2     // the status dibits: 10, "unknown, for talkaround"
static imbe_encoder enc OVERLAY_BSS;
static uint8_t tx_imbe[9][18] OVERLAY_BSS;
static uint8_t tx_unit[P25_FRAME_MAX] OVERLAY_BSS;
volatile uint32_t p25_tx_source; // 0 the mic, 1 the test frames of p25_phy_tx_frame(), 2 a 1011 Hz tone into the
                                 // encoder (the P25 test tone; 1 and 2 paced by the mic); over the cable
#define TONE_STEP ((uint32_t)(1011ull * 4294967296ull / 8000ull)) // 1011 Hz at 8 kHz, 2^32 a turn
#define TONE_LEVEL 2048 // x cos (Q12): 8192 peak, about -12 dBFS
// Blocks of +3, -3, ... before the HDU (the MMDVM preamble, 0x77 bytes); none by default, as a standard transmitter:
// an MMDVM hotspot took any sync (2 bits wrong at most) as the start of frames in step with it and missed the real
// ones for 4 LDU times; a TDU misled it too. Over the cable
volatile uint32_t p25_tx_lead = 0;
// The RF on once this many IMBE frames of the first LDU are encoded; 0: at the key. The preamble and the HDU (4.75
// blocks) go out meanwhile; the LDU goes into the FIFO frame by frame (p25_tx_ldu_ready()), its first frame some 50 ms
// after the key, the 5th block (the HDU's end and the LDU's start) is taken about 90 ms after the RF on. Measured
// (2026-11-12): key to speaker 415 ms after 4 frames, 302 - 322 ms at the key; no underrun at 0. Over the cable
volatile uint32_t p25_tx_rf_after = 0;
volatile uint32_t p25_tx_low_power; // not 0: 50 mW (tests with the radios side by side); over the cable
volatile uint32_t p25_tx_fn0;    // the first test frame's number (tells test transmissions apart)
volatile uint32_t p25_tx_stats[4]; // calls, LDUs, encoder frames, mic buffers

static uint32_t now_ms(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

// The event log (ms, event, arg) for the delays, read over the cable (cleared by writing p25_ev_n 0): 1 the key, 2 an
// LDU into the FIFO (arg: its number), 3 the RF on (p25_phy_tx_begin() done), 10 a data unit received (arg: DUID);
// from the others (p25_ev_log(), tools/debug/voice_delay.py)
#if defined(OPENDMR_DEBUG_P25) || defined(OPENDMR_DELAY_LOG)
#define P25_EV 64
#else
#define P25_EV 1 // the first event only (Makefile DEBUG=p25 or DELAY_LOG)
#endif
struct {
    uint32_t ms;
    uint16_t event, arg;
} p25_ev[P25_EV];
volatile uint32_t p25_ev_n;

void p25_ev_log(uint16_t event, uint16_t arg)
{
    ev(event, arg);
}

static void ev(uint16_t event, uint16_t arg)
{
    uint32_t i = p25_ev_n;
    if (i < P25_EV) {
        p25_ev[i].ms = now_ms();
        p25_ev[i].event = event;
        p25_ev[i].arg = arg;
        p25_ev_n = i + 1;
    }
}

// The UI told when the call begins, its caller or talk group becomes known or changes, and it ends (the screens show
// the caller panel, qso_panel.c); a caller goes into Last heard with its text from the contacts or the DMR IDs (a
// P25 unit ID is the DMR ID on the amateur networks)
static struct {
    bool active;
    uint32_t src;
    uint32_t tg_or_pc;
} published;

static void call_publish(void)
{
    uint32_t tg_or_pc = p25_call_tg_or_pc(&call);
    char text[LAST_HEARD_TEXT_SIZE];

    if ((call.active == published.active) && (call.src == published.src) && (tg_or_pc == published.tg_or_pc)) {
        return;
    }
    // a call with no identity (source 0 or all units, #324) not listed: nothing to show or call back
    if (call.active && (call.src != 0) && (call.src != P25_UNIT_ALL) &&
        ((call.src != published.src) || (tg_or_pc != published.tg_or_pc))) {
        text[0] = '\0';
        if (dmr_ids_lookup_for(CODEPLUG_MODE_P25)) {
            dmr_ids_caller_text(call.src, text, sizeof(text));
        }
        last_heard_add(call.src, tg_or_pc, LAST_HEARD_TS_UNKNOWN, text[0] ? text : NULL);
    }
    published.active = call.active;
    published.src = call.src;
    published.tg_or_pc = tg_or_pc;

    ui_event_t ev = {.type = UI_EVENT_DATA, .what = UI_DATA_SIGNAL};

    ui_post(&ev);
}

// The call ended. hang: a followed call's end (its TDU, its voice gone), the radio on the voice channel
// extra_options_p25_hang_ms() (a reply there played, as a call of its own); else, or after it, back to the control
// channel at once
static void call_end(bool hang)
{
    bool was_active = call.active; // a followed call can end before its voice came
    hang = hang && was_active && following_call && !call.encrypted && (extra_options_p25_hang_ms() > CALL_TIMEOUT);
    bool restore_control = following_call && !hang;
    if (following_call && call.encrypted) { // found encrypted on the voice channel: its updates not followed
        note_encrypted(call.tgid, true);
    }
    if (call.active) {
        p25_call_log_t *l = &p25_call_log[p25_call_log_head % P25_CALL_LOG];
        l->start_ms = call_start_ms;
        l->end_ms = now_ms();
        l->nac = call.nac;
        l->tgid = call.tgid;
        l->src = call.src;
        l->dst = call.dst;
        l->lco = call.lco;
        l->encrypted = call.encrypted;
        l->ldus = p25_radio_stats.ldus - call_start_stats.ldus;
        l->lc_bad = p25_radio_stats.lc_bad - call_start_stats.lc_bad;
        l->imbe_frames = p25_radio_stats.imbe_frames - call_start_stats.imbe_frames;
        l->imbe_repeat = p25_radio_stats.imbe_repeat - call_start_stats.imbe_repeat;
        p25_call_log_head++;
    }
    call.active = false;
    call.voice_freq = 0;
    following_call = hang;
    hanging = hang;
    if (hang) {
        followed_at = xTaskGetTickCount();
    }
    if (was_active) {
        voice_play_end(); // what is queued played out, then the speaker off
    }
    if (restore_control && control_frequency != 0) {
        radio_p25_follow_frequency(control_frequency);
    }
    call_publish();
}

static void call_begin(void)
{
    if (!call.active) {
        hanging = false; // a reply in the hang: a call of its own
        memset(&call, 0, sizeof(call));
        call.active = true;
        imbe_dec_init(&dec);
        last_ldu = xTaskGetTickCount(); // the timeout from now (else the last call's time ends it at once)
        voice_play_prepare();           // the speaker on while the voice comes (the HDU is before it)
        call_start_stats = p25_radio_stats;
        call_start_ms = now_ms();
        if (following_call) { // the grant's until the voice says (an encrypted one not played from its start)
            call.tgid = followed.group_id;
            call.src = followed.source_id;
            call.src_known = true;
            call.encrypted = (followed.service_options & P25_SERVICE_ENCRYPTED) != 0;
            call.voice_freq = followed_freq;
        }
    }
}

// The channel's NAC: a call with another one isn't ours (as CTCSS in FM)
static bool nac_ours(uint16_t nac)
{
    uint16_t want = tx_nac;

    return (want == CODEPLUG_P25_NAC_RX_ANY) || (want == 0xF7F) || (nac == want);
}

void p25_radio_set_target(uint16_t nac, uint16_t tgid)
{
    tx_nac = (uint16_t)(nac & CODEPLUG_P25_NAC_MAX);
    tx_tgid = (tgid != 0) ? tgid : 1;
}

// The group calls of the channel's RX group list (16 bits), read from the flash here (the radio task, at the start)
// and not by follow_grant() (the receive task)
static void load_rx_group(void)
{
    codeplug_channel_t channel;
    codeplug_contact_t contact;

    rx_group_count = 0;
    if (!radio_get_channel(&channel) || (channel.rx_group_list == 0)) {
        return;
    }
    for (int i = 0; i < CODEPLUG_RX_GROUP_CONTACTS; i++) {
        int index = codeplug_rx_group_contact(channel.rx_group_list, i); // 0: after the last one

        if (index == 0) {
            break;
        }
        if (codeplug_get_contact(index, &contact) && (contact.call_type == CODEPLUG_CALL_GROUP) &&
            (contact.id != 0) && (contact.id <= UINT16_MAX)) {
            rx_group[rx_group_count++] = (uint16_t)contact.id;
        }
    }
}

// A talk group heard encrypted (a grant's service options, or the call followed): its grant updates, which carry no
// service options, are not followed with the DMR filter at None; heard in clear: taken off
static void note_encrypted(uint16_t group_id, bool encrypted)
{
    for (int i = 0; i < ENCRYPTED_GROUPS; i++) {
        if (encrypted_groups[i] == group_id) {
            if (!encrypted) {
                encrypted_groups[i] = 0;
            }
            return;
        }
    }
    if (encrypted && (group_id != 0)) {
        encrypted_groups[encrypted_next] = group_id;
        encrypted_next = (encrypted_next + 1) % ENCRYPTED_GROUPS;
    }
}

static bool group_encrypted(uint16_t group_id)
{
    for (int i = 0; i < ENCRYPTED_GROUPS; i++) {
        if (encrypted_groups[i] == group_id) {
            return true;
        }
    }
    return false;
}

// A grant followed: with a talk group held (p25_radio_hold()) only its own; else unless its talk group is locked out (p25_lockouts.h), by the DMR filter of the quick menu (as
// dmr_tg_filter()): None every group call in clear (an encrypted one would take the radio away from the others, with
// nothing played; note_encrypted()); TGL the selected talk group or one of the channel's RX group list; TG and Ct the
// selected talk group
static bool grant_wanted(const p25_group_grant *grant)
{
    if (grant->group_id == 0) {
        return false;
    }
    uint16_t held = hold_group;

    if (held != 0) { // the talk group held: it alone, whatever the filter
        return grant->group_id == held;
    }
    if (p25_lockouts_has(grant->group_id)) {
        return false;
    }
    switch (settings.dmr_destination_filter) {
    case DMR_DESTINATION_FILTER_NONE:
        return ((grant->service_options & P25_SERVICE_ENCRYPTED) == 0) && !group_encrypted(grant->group_id);
    case DMR_DESTINATION_FILTER_RXG:
        for (int i = 0; i < rx_group_count; i++) {
            if (rx_group[i] == grant->group_id) {
                return true;
            }
        }
        break;
    default:
        break;
    }
    return p25_group_grant_matches_target(grant, tx_tgid);
}

// A voice frame decoded into the playback's queue (an encrypted call's: not played, no key)
static void voice(const uint8_t imbe[18])
{
    int16_t *out = voice_play_frame();
    if (!out) { // the playback fell behind: the newest frame dropped
        p25_radio_stats.pcm_drops++;
        return;
    }
    int kind = imbe_dec_frame(&dec, imbe, out);
    p25_radio_stats.imbe_frames++;
    if (kind != 'V') {
        p25_radio_stats.imbe_repeat++;
    }
    if (call.encrypted) {
        return;
    }
    voice_play_put();
}

static bool follow_grant(const p25_group_grant *grant)
{
    uint64_t frequency_hz;
    if (!grant_wanted(grant) ||
        !p25_band_plan_frequency(&band_plan, grant->channel_id, grant->channel_number, &frequency_hz) ||
        (frequency_hz / 10 > UINT32_MAX)) {
        return false;
    }
    uint32_t frequency = (uint32_t)(frequency_hz / 10);
    if (!codeplug_frequency_is_valid(frequency) || (frequency == control_frequency) ||
        !radio_p25_follow_frequency(frequency)) {
        return false;
    }

    // nothing shown until the voice channel has the call: the control channel stays quiet (poll(): none, back)
    following_call = true;
    followed = *grant;
    followed_freq = frequency;
    followed_at = xTaskGetTickCount();
    return true;
}

static void tsdu(const p25_frame *frame)
{
    // While following a call the control channel isn't heard: its grants after it
    if (!trunk_follow_enabled || following_call) {
        return;
    }
    tsdu_at = xTaskGetTickCount();
    tsdu_heard = true;
    for (int i = 0; i < frame->ntsbk; i++) {
        p25_band_plan_update(&band_plan, &frame->tsbk[i]);
    }
    p25_group_grant grants[2];
    for (int i = 0; i < frame->ntsbk; i++) {
        int count = p25_group_grants(&frame->tsbk[i], grants);
        for (int j = 0; j < count; j++) {
            if (frame->tsbk[i].opcode != P25_GRANT_UPDATE) {
                note_encrypted(grants[j].group_id, (grants[j].service_options & P25_SERVICE_ENCRYPTED) != 0);
            }
            if (follow_grant(&grants[j])) {
                return;
            }
        }
    }
}

// An LDU1 link control that says who calls whom: group voice (LCO 0x00) or unit to unit (0x03), in the standard
// format (MFID 0x00 / 0x01), and Motorola's group regroup voice channel user (MFID 0x90 LCO 0x00: the supergroup and
// the caller in the standard's places, sent on patched / regrouped talk groups, #610). A trunked system's voice channel
// also sends others between them (0x02 group voice channel update: channels and groups of other calls; makers' other
// ones, Motorola's 0x03 regroup add too): read as a call, they gave the TG and the caller as numbers jumping between
// calls (#345)
static bool lc_is_call(const p25_lc *lc)
{
    bool standard = (lc->mfid == 0x00) || (lc->mfid == 0x01);

    return ((lc->lco == 0x00) && (standard || (lc->mfid == P25_MFID_MOTOROLA))) || ((lc->lco == 0x03) && standard);
}

static void unit(int duid)
{
    const p25_frame *f = &rx.frame;
    p25_radio_stats.units++;
    if (!nac_ours(f->nac)) {
        p25_radio_stats.nac_other++;
        return;
    }
    ev(10, (uint16_t)duid);
    heard_at = xTaskGetTickCount();
    heard = true;
    heard_nac = f->nac | 0x8000; // bit 15: one heard (0 is a NAC too)
    radio_eco_activity(); // the receive power saving ends (it knows the FM carrier and the DMR sync only)
    switch (duid) {
    case P25_DUID_HDU:
        call_begin();
        last_ldu = xTaskGetTickCount();
        call.nac = f->nac;
        if (f->es.ok) {
            call.tgid = f->tgid;
            call.encrypted = (f->es.algid != P25_ALGID_CLEAR) && (f->es.algid != 0);
        }
        break;
    case P25_DUID_LDU1:
    case P25_DUID_LDU2:
        call_begin();
        call.nac = f->nac;
        last_ldu = xTaskGetTickCount();
        p25_radio_stats.ldus++;
        if (duid == P25_DUID_LDU1) {
            if (f->lc.ok && !f->lc.protect && lc_is_call(&f->lc)) {
                call.lco = f->lc.lco;
                call.tgid = f->lc.tgid;
                call.src = f->lc.src;
                call.dst = f->lc.dst;
                call.src_known = true;
            } else if (!f->lc.ok) {
                p25_radio_stats.lc_bad++;
            }
        } else if (f->es.ok) {
            call.encrypted = (f->es.algid != P25_ALGID_CLEAR) && (f->es.algid != 0);
        }
        for (int k = ldu_voiced; k < 9; k++) { // the ones not decoded as they came (receive())
            voice(f->imbe[k]);
        }
        break;
    case P25_DUID_TDU:
    case P25_DUID_TDULC:
        if (call.active) {
            call_end(true); // the voice queued plays out
        }
        break;
    case P25_DUID_TSDU:
        tsdu(f);
        break;
    default:
        break;
    }
    call_publish();
}

// Each voice frame of an LDU decoded as soon as it is in (p25_rx_ldu_frames()), not with the whole LDU 180 ms later:
// the call's delay that much shorter. The LDU's LC / ES and the rest at its end (unit()).
static void receive(uint8_t dibit)
{
    int duid = p25_rx_dibit(&rx, dibit);
    if (duid >= 0) {
        unit(duid);
        ldu_voiced = 0;
        return;
    }
    int ready = p25_rx_ldu_frames(&rx);
    if (ready < 0) {
        ldu_voiced = 0;
    } else if ((ready > ldu_voiced) && nac_ours(rx.frame.nac)) {
        call_begin();
        last_ldu = xTaskGetTickCount();
        while (ldu_voiced < ready) {
            uint8_t imbe[18];
            p25_rx_ldu_frame(&rx, ldu_voiced++, imbe);
            voice(imbe);
        }
    }
}

// the demodulator's dibits (P25_DEMOD_LOST: the signal lost, the receiver hunts again); the tap in blocks of 144
static void on_dibit(void *ctx, int dibit)
{
    (void)ctx;
    if (dibit == P25_DEMOD_LOST) {
        p25_rx_init(&rx, P25_NAC_ANY);
        ldu_voiced = 0;
        return;
    }
    receive((uint8_t)dibit);
    tap_dibits[tap_n++] = (uint8_t)dibit;
    if (tap_n == 144) {
        tap_n = 0;
        p25_radio_stats.blocks++;
        p25_tap_block_t *t = &p25_tap[p25_tap_head % P25_TAP_BLOCKS];
        t->ms = now_ms();
        t->type = P25_TAP_AIR;
        for (int i = 0; i < 36; i++) {
            t->data[i] = (uint8_t)((tap_dibits[4 * i] << 6) | (tap_dibits[4 * i + 1] << 4) |
                                   (tap_dibits[4 * i + 2] << 2) | tap_dibits[4 * i + 3]);
        }
        p25_tap_head++;
    }
}

/* ---- receiving (afrx.c runs it) ---- */

static const voice_play_cfg_t play_cfg = {
    .frames = &pcm[0][0],
    .count = PCM_FRAMES,
    .start = PLAY_START,
    .start_ms = PLAY_START_MS,
    .underruns = &p25_radio_stats.underruns,
    .agc = true,
};

// the receiver from scratch: starting, and after transmitting
static void rx_init(void)
{
    p25_demod_init(&dm, on_dibit, NULL);
    p25_rx_init(&rx, P25_NAC_ANY);
    imbe_dec_init(&dec);
    ldu_voiced = 0;
    tap_n = 0;
    memset(&call, 0, sizeof(call));
}

static void samples(int16_t *x, int n)
{
    if (retune_reset) {
        retune_reset = false;
        p25_demod_init(&dm, on_dibit, NULL);
        p25_rx_init(&rx, P25_NAC_ANY);
        imbe_dec_init(&dec);
        ldu_voiced = 0;
        tap_n = 0;
    }
    p25_demod_samples(&dm, x, n);
}

static void poll(void)
{
    bool control = p25_radio_control_heard();

    if (control != control_shown) { // the "CC" by the NAC: drawn again
        control_shown = control;
        ui_event_t ev = {.type = UI_EVENT_DATA, .what = UI_DATA_SIGNAL};
        ui_post(&ev);
    }
    uint16_t drop = drop_group;
    if (drop != 0) {
        drop_group = 0;
        if (following_call && (call.active || hanging) && (followed.group_id == drop)) {
            call_end(false); // back to the control channel
        }
    }
    uint32_t wait = hanging ? extra_options_p25_hang_ms() : CALL_TIMEOUT;
    if (call.active && ((xTaskGetTickCount() - last_ldu) >= pdMS_TO_TICKS(CALL_TIMEOUT))) {
        call_end(true);
    } else if (following_call && !call.active && ((xTaskGetTickCount() - followed_at) >= pdMS_TO_TICKS(wait))) {
        call_end(false); // no voice on the voice channel (or no reply in the hang): back to the control channel
    }
}

static void end_call(void)
{
    if (call.active || hanging) {
        call_end(false);
    }
}

/* A transmission while the PTT stays held (afrx.c: the playback and the recording off): the mic on, 20 ms frames into
   the encoder, 9 frames an LDU (LDU1, LDU2 in turn) into the physical layer's FIFO after an HDU; the transmitter
   keyed at once (p25_tx_rf_after 0: the HDU goes out while the first frames are encoded). The PTT released: the LDU
   finished with silence, an LDU2 last, a TDU; once sent, back to receive (afrx.c). */
static void transmit(void)
{
    ev(1, 0);
    afrx_fifo_prepare(MODEM_MOD_SCALE_ONE); // the mic on, the FIFO empty, P25's deviation (the modem's calibration)
    imbe_enc_init(&enc);

    p25_lc lc;
    memset(&lc, 0, sizeof(lc));
    lc.lco = 0x00;
    lc.tgid = TX_TGID;
    lc.src = codeplug_get_dmr_id() & 0xFFFFFF;
    p25_lc_pack(&lc);
    p25_es es;
    memset(&es, 0, sizeof(es));
    es.algid = P25_ALGID_CLEAR;
    for (uint32_t k = 0; k < p25_tx_lead; k++) {
        for (uint32_t i = 0; i < P25_PHY_BLOCK_BYTES * 4; i++) {
            tx_unit[i] = (i & 1) ? 3 : 1;
        }
        p25_phy_tx_put(tx_unit, P25_PHY_BLOCK_BYTES * 4);
    }
    p25_phy_tx_put(tx_unit, p25_tx_hdu(tx_unit, TX_NAC, &es, 0, TX_TGID, TX_STATUS));

    int16_t mic[IMBE_N];
    uint32_t tone_phase = 0;
    int halves = 0, nf = 0;
    uint32_t k = 0, fn = p25_tx_fn0;
    bool started = false, ending = false;
    int ldu_put = 0; // dibits of the LDU being sent in the FIFO already
    p25_tx_stats[0]++;
    bool failed = false;
    if (p25_tx_rf_after == 0) { // at once: the preamble and the HDU out while the first frames are encoded
        failed = !afrx_fifo_key(p25_tx_low_power != 0);
        if (!failed) {
            ev(3, 0);
            started = true;
        }
    }
    while (!failed) {
        if (!afrx_ptt_held()) {
            ending = true;
        }
        if (ending && !started && (k == 0) && (nf == 0)) {
            break; // released before anything was sent
        }
        bool frame = false;
        if (ending) {
            if (p25_phy_tx_room() > 2 * P25_FRAME_MAX) { // silence, as fast as the FIFO takes it
                memset(mic, 0, sizeof(mic));
                frame = true;
            }
        } else if (sound_mic_take(&mic[80 * halves])) {
            p25_tx_stats[3]++;
            if (++halves == 2) {
                halves = 0;
                frame = true;
            }
        }
        if (!frame) {
            vTaskDelay(pdMS_TO_TICKS(2));
            continue;
        }
        if ((p25_tx_source == 2) && !ending) {
            for (int i = 0; i < IMBE_N; i++) {
                mic[i] = (int16_t)((cos_q12(tone_phase) * TONE_LEVEL) >> 10);
                tone_phase += TONE_STEP;
            }
        }
        uint8_t u[88];
        int have;
        if (p25_tx_source == 1) {
            p25_phy_tx_frame(fn++, u);
            have = 1;
        } else {
            have = imbe_enc_frame(&enc, mic, u);
        }
        if (!have) {
            continue;
        }
        p25_tx_stats[2]++;
        imbe_encode_frame(u, tx_imbe[nf++]);
        // the LDU as far as its frames encoded fix it into the FIFO now (p25_tx_ldu_ready()), not all of it once the
        // ninth is: a frame goes out about as soon as it is encoded
        int ready = p25_tx_ldu_ready((int)nf);
        if (ready > ldu_put) {
            uint8_t lsd[2] = {0, 0};
            p25_tx_ldu(tx_unit, TX_NAC, (k & 1) ? P25_DUID_LDU2 : P25_DUID_LDU1, (const uint8_t(*)[18])tx_imbe, &lc,
                       &es, lsd, TX_STATUS);
            p25_phy_tx_put(tx_unit + ldu_put, ready - ldu_put);
            ldu_put = ready;
        }
        if (!started && (nf >= (int)p25_tx_rf_after)) { // the preamble and the HDU are in the FIFO already
            if (!afrx_fifo_key(p25_tx_low_power != 0)) {
                break;
            }
            ev(3, (uint16_t)nf);
            started = true;
        }
        if (nf < 9) {
            continue;
        }
        nf = 0;
        ldu_put = 0;
        k++;
        ev(2, (uint16_t)k);
        p25_tx_stats[1]++;
        if (ending && ((k & 1) == 0)) {
            break; // an LDU2 last
        }
    }
    if (started) {
        p25_phy_tx_put(tx_unit, p25_tx_tdu(tx_unit, TX_NAC, TX_STATUS));
    }
    afrx_fifo_finish(started); // sent out, the RF off, the mic off
}

// the recording's samples until the task reads them (p25_phy.c afrec_ring(): the 1 ms tick writes)
#define REC_RING 1024
static int16_t rec_ring[REC_RING] OVERLAY_BSS;

static const afrx_ops_t ops = {
    .bw = AFREC_BW_FLAT, // no band-pass, no de-emphasis
    .rate = AFREC_19K2, // the recording at 19.2 kHz (p25_phy.c)
    .ring = rec_ring,
    .ring_n = REC_RING,
    .overlay = OVERLAY_P25,
    .play = &play_cfg,
    .rx_init = rx_init,
    .samples = samples,
    .poll = poll,
    .end_call = end_call,
    .transmit = transmit,
};

void p25_radio_transmit(bool on)
{
    afrx_ptt(on);
}

bool p25_radio_transmitting(void)
{
    return afrx_transmitting();
}

bool p25_radio_heard_within(uint32_t ms)
{
    return heard && ((xTaskGetTickCount() - heard_at) < pdMS_TO_TICKS(ms));
}

uint16_t p25_radio_shown_nac(uint16_t channel_nac)
{
    uint16_t value = heard_nac;
    bool any = (channel_nac == CODEPLUG_P25_NAC_RX_ANY) || (channel_nac == 0xF7F);

    return (any && (value != 0)) ? (uint16_t)(value & CODEPLUG_P25_NAC_MAX) : channel_nac;
}

void p25_radio_start(void)
{
    uint32_t control_before = control_frequency;

    p25_band_plan_reset(&band_plan);
    control_frequency = radio_rx_frequency();
    trunk_follow_enabled = radio_p25_follow_allowed();
    if (!trunk_follow_enabled || (control_frequency != control_before)) {
        hold_group = 0; // left the trunking channel: the hold ends
    }
    rx_group_count = 0;
    memset(encrypted_groups, 0, sizeof(encrypted_groups));
    if (trunk_follow_enabled) {
        load_rx_group();
    }
    following_call = false;
    hanging = false;
    drop_group = 0;
    retune_reset = false;
    tsdu_heard = false;
    control_shown = false;
    heard_nac = 0; // another channel: its NAC isn't known
    if (afrx_start(&ops)) {
        heard = false;
        memset(&published, 0, sizeof(published));
    }
}

bool p25_radio_following(void)
{
    return following_call;
}

uint16_t p25_radio_followed_group(void)
{
    return (following_call && call.active) ? followed.group_id : 0; // the grant's: the one a lockout keeps out
}

void p25_radio_drop_group(uint16_t tg)
{
    drop_group = tg;
}

void p25_radio_hold(uint16_t tg)
{
    hold_group = tg;
}

uint16_t p25_radio_held_group(void)
{
    return trunk_follow_enabled ? hold_group : 0;
}

void p25_radio_stop(void)
{
    if (!afrx_running(&ops)) {
        return;
    }
    afrx_stop();
    call.active = false;
    following_call = false;
    hanging = false;
    retune_reset = false;
    call_publish();
}

void p25_radio_rx_retuned(void)
{
    retune_reset = true;
}

bool p25_radio_control_heard(void)
{
    if (!trunk_follow_enabled) {
        return false;
    }
    return following_call || (tsdu_heard && ((xTaskGetTickCount() - tsdu_at) < pdMS_TO_TICKS(1000)));
}

uint32_t p25_call_tg_or_pc(const p25_call_t *c)
{
    return (c->lco == P25_LCO_UNIT) ? (((uint32_t)LAST_HEARD_PC_FLAG << 24) | (c->dst & 0xFFFFFF)) : c->tgid;
}

bool p25_radio_call(p25_call_t *out)
{
    *out = call;
    return call.active;
}
