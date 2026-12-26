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
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDER AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES,
 * INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
 * SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY,
 * WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

/*
 * OpenDMR, the cable command line's commands of the radio (cli.h, docs/cli.md): APRS, text messages, a
 * test data burst; the state groups "radio" and "aprs".
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sstv_rx.h"
#include "sstv_store.h"
#include "sstv_tx.h"
#include "codeplug.h"
#include "radio.h"
#include "radio_hooks.h"
#include "trx.h"
#include "scan.h"
#include "extra_options.h"
#include "aprs.h"
#include "aprs_dmr.h"
#include "sms.h"
#include "dmr_ep_glue.h"
#include "dmr_soft.h"
#include "dmr.h"
#include "ysf_radio.h"
#include "systime.h"
#include "ssb_tx.h"
#include "cli.h"

/* ---- The state ---- */

// "radio": receiving, transmitting, the radio task's state, the signal, the scan lockouts, the RF chip
static void state_radio(cli_out_t *out)
{
    uint16_t rf_id;
    uint16_t rf_3d;

    cli_put(out, "receiving", "%d", radio_is_receiving() ? 1 : 0);
    cli_put(out, "transmitting", "%d", radio_is_transmitting() ? 1 : 0);
    cli_put(out, "radio", "%s", radio_state_name());
    cli_put(out, "dbm", "%d", radio_signal_dbm());
    cli_put(out, "signal", "%u", (unsigned)radio_signal_raw()); // FD6818 0x67 bits 8:0 halved, the last reading
    cli_put(out, "noise", "%u", (unsigned)radio_noise());       // FD6818 0x65, the last reading
    cli_put(out, "lockouts", "%u,%u,%d", (unsigned)scan_skipped_channels.count,
             (unsigned)scan_skipped_frequencies.count, scan_skip_count()); // temp channels, temp and saved frequencies
    trx_start_ids(&rf_id, &rf_3d);
    cli_put(out, "rf_lock", "%d", trx_locked() ? 1 : 0); // 0: the synthesizer didn't lock at power on, no transmitting
    cli_put(out, "rf_chip", "%04x,%04x", (unsigned)rf_id, (unsigned)rf_3d); // FD6818 0x00 and 0x3D at start
    cli_put(out, "rf_name", "%s", trx_chip_name() ? trx_chip_name() : "?");
    cli_put(out, "rf_on_air", "%d", radio_rf_on_air() ? 1 : 0);
}

// "aprs": where positions go, the gateway, the beacon's flags and position
static void state_aprs(cli_out_t *out)
{
    uint32_t flags;
    int32_t lat;
    int32_t lon;

    cli_put(out, "aprs_via", "%u", (unsigned)extra_options_aprs_via());
    cli_put(out, "aprs_gateway", "%u", (unsigned)extra_options_aprs_dmr_gateway());
    aprs_debug_status(&flags, &lat, &lon);
    cli_put(out, "aprs_flags", "%lu", (unsigned long)flags);
    cli_put(out, "aprs_lat", "%ld", (long)lat);
    cli_put(out, "aprs_lon", "%ld", (long)lon);
}

// "sms": the DMR text messages' format (dmr_sms.h DMR_SMS_x), to read before a test changes it; the mode the channel
// sends in (-1 none), the last message's state (SMS_SENDING ..), the boxes
static void state_sms(cli_out_t *out)
{
    cli_put(out, "sms_format", "%u", (unsigned)sms_dmr_format());
    cli_put(out, "sms_mode", "%d", sms_channel_mode());
    cli_put(out, "sms_state", "%d", sms_sending_state());
    cli_put(out, "sms_inbox", "%d", sms_count(SMS_INBOX));
    cli_put(out, "sms_outbox", "%d", sms_count(SMS_OUTBOX));
    cli_put(out, "sms_unread", "%d", sms_unread());
}

// "ysf": the last YSF call (the fields stay after it ends), its position from the DT fields
static void state_ysf(cli_out_t *out)
{
    ysf_call_t call;
    bool active = ysf_radio_call(&call);

    cli_put(out, "ysf_active", "%d", active ? 1 : 0);
    cli_put(out, "ysf_src", "%s", call.src);
    cli_put(out, "ysf_dst", "%s", call.dst);
    cli_put(out, "ysf_dgid", "%u", (unsigned)call.dgid);
    cli_put(out, "ysf_has_location", "%d", call.has_location ? 1 : 0);
    cli_put(out, "ysf_lat", "%ld", (long)call.latitude_e5);
    cli_put(out, "ysf_lon", "%ld", (long)call.longitude_e5);
}

// "sstv": the receiver (wanted, its state, the image's mode, frames decoded / stored of all, sync %, offset Hz, images
// begun, frames dropped), the sender (its state, the last result, frames sent / late), the slots (valid, mode,
// frames written, end mark)
static void state_sstv(cli_out_t *out)
{
    sstv_rx_status_t rx;
    sstv_tx_status_t tx;
    sstv_slot_info slot;

    sstv_rx_status(&rx);
    sstv_tx_status(&tx);
    cli_put(out, "sstv_rx", "%d %d %d %u/%u/%u %u %d %lu %lu", sstv_rx_wanted() ? 1 : 0, (int)rx.state, (int)rx.mode,
            (unsigned)rx.decoded, (unsigned)rx.stored, (unsigned)rx.frames, (unsigned)rx.sync, (int)rx.offset,
            (unsigned long)rx.images, (unsigned long)rx.dropped);
    cli_put(out, "sstv_tx", "%d %d %d %u/%u %lu %lu", (int)tx.state, (int)tx.result, (int)tx.mode, (unsigned)tx.sent,
            (unsigned)tx.frames, (unsigned long)tx.late, (unsigned long)tx.sendings);
    for (int i = 0; i < SSTV_SLOTS; i++) {
        bool ok = sstv_store_info(i, &slot) && slot.valid;
        cli_put(out, (i == SSTV_SLOT_RX) ? "sstv_slot_rx" : "sstv_slot_tx", "%d %d %u/%u %u", ok ? 1 : 0,
                ok ? (int)slot.mode : -1, ok ? (unsigned)slot.written : 0u, ok ? (unsigned)slot.frames : 0u,
                ok ? (unsigned)slot.end : 0xFFu);
    }
}

// "ep": DMR Enhanced Privacy receiver diagnostics (docs/dmr-ep.md)
static void state_ep(cli_out_t *out)
{
    const volatile dmr_ep_stats_t *s = dmrEpStats();
    bool encrypted, ready;
    uint8_t alg, key_id;
    uint32_t mi;
    uint8_t k_alg, k_id, k[5];

    cli_put(out, "ep_keys_in_codeplug", "%d", dmrEpKeysConfigured() ? 1 : 0);
    for (unsigned i = 0; i < DMR_EP_KEY_SLOTS; i++) {
        char name[16];
        snprintf(name, sizeof(name), "ep_key%u", i);
        if (dmrEpKeyForSlot(i, &k_alg, &k_id, k)) {
            cli_put(out, name, "alg=%u id=%u", (unsigned)k_alg, (unsigned)k_id);
        } else {
            cli_put(out, name, "-");
        }
    }
    dmrEpCallInfo(&encrypted, &ready, &alg, &key_id, &mi);
    cli_put(out, "ep_call_encrypted", "%d", encrypted ? 1 : 0);
    cli_put(out, "ep_call_ready", "%d", ready ? 1 : 0);
    cli_put(out, "ep_call_alg", "%u", (unsigned)alg);
    cli_put(out, "ep_call_key_id", "%u", (unsigned)key_id);
    cli_put(out, "ep_call_mi", "%08lX", (unsigned long)mi);
    cli_put(out, "ep_rx_ints", "%lu", (unsigned long)s->rx_ints);
    cli_put(out, "ep_rx_voice", "%lu", (unsigned long)s->rx_voice);
    cli_put(out, "ep_rx_emb_pi_bit", "%lu", (unsigned long)s->rx_emb_pi);
    cli_put(out, "ep_encrypted_calls", "%lu", (unsigned long)s->encrypted_calls);
    cli_put(out, "ep_lc_count", "%lu", (unsigned long)s->lc_count);
    cli_put(out, "ep_lc_last", "flco=%02X fid=%02X so=%02X", (unsigned)s->lc_last[0], (unsigned)s->lc_last[1],
            (unsigned)s->lc_last[2]);
    cli_put(out, "ep_pi_count", "%lu", (unsigned long)s->pi_count);
    cli_put(out, "ep_pi_ours", "%lu", (unsigned long)s->pi_ours);
    cli_put(out, "ep_pi_no_key", "%lu", (unsigned long)s->pi_no_key);
    cli_put(out, "ep_field", "ok=%lu bad=%lu", (unsigned long)s->field_ok, (unsigned long)s->field_bad);
    cli_put(out, "ep_iv", "ok=%lu bad=%lu match=%lu resync=%lu", (unsigned long)s->iv_ok, (unsigned long)s->iv_bad,
            (unsigned long)s->iv_match, (unsigned long)s->iv_resync);
    cli_put(out, "ep_late_entries", "%lu", (unsigned long)s->late_entries);
    cli_put(out, "ep_ready_calls", "%lu", (unsigned long)s->ready_calls);
    cli_put(out, "ep_keys_read", "ok=%lu failed=%lu", (unsigned long)s->keys_read_ok, (unsigned long)s->keys_read_failed);
    cli_put(out, "ep_tx", "encrypted=%lu clear_no_slot=%lu clear_no_key=%lu last_slot=%d", (unsigned long)s->tx_encrypted,
            (unsigned long)s->tx_clear_no_slot, (unsigned long)s->tx_clear_no_key, (int)s->tx_last_slot);
    {
        char hex[21];
        for (int i = 0; i < 10; i++) {
            sprintf(hex + 2 * i, "%02X", s->pi_last[i]);
        }
        cli_put(out, "ep_pi_last", "%s", hex);
    }
    cli_put(out, "ep_bursts_decrypted", "%lu", (unsigned long)s->bursts_decrypted);
    cli_put(out, "ep_bursts_muted", "%lu", (unsigned long)s->bursts_muted);
    // the software receiver's own counters: audio halves it missed, the longest it was busy and the longest a voice frame took
    // to decode (us), bursts, syncs, voice lost / found again, EMBs read / not read, calls
    cli_put(out, "ep_soft", "halves=%lu missed=%lu busy_us_max=%lu dec_us_max=%lu bursts=%lu syncs=%lu lost=%lu relocks=%lu "
            "emb_ok=%lu emb_bad=%lu calls=%lu", (unsigned long)dmr_soft_stats.halves, (unsigned long)dmr_soft_stats.missed_halves,
            (unsigned long)dmr_soft_stats.busy_us_max, (unsigned long)dmr_soft_stats.dec_us_max,
            (unsigned long)dmr_soft_stats.bursts, (unsigned long)dmr_soft_stats.syncs, (unsigned long)dmr_soft_stats.lost,
            (unsigned long)dmr_soft_stats.relocks, (unsigned long)dmr_soft_stats.emb_ok, (unsigned long)dmr_soft_stats.emb_bad,
            (unsigned long)dmr_soft_stats.calls);
    for (int t = 0; t < 16; t++) {
        if (s->data_ok[t] || s->data_bad[t]) {
            char name[24];
            snprintf(name, sizeof(name), "ep_data_type_%d", t);
            cli_put(out, name, "ok=%lu bad=%lu", (unsigned long)s->data_ok[t], (unsigned long)s->data_bad[t]);
        }
    }
}

const cli_state_t cli_radio_states[] = {
    {"radio", state_radio},
    {"aprs", state_aprs},
    {"sms", state_sms},
    {"ep", state_ep},
    {"ysf", state_ysf},
    {"sstv", state_sstv},
    {NULL, NULL},
};

/* ---- A test data burst: the radio task's data path without the DMR engine ("sent" for ms, or failing at once; the
   LED and the transmitting state as a real one, no RF) ---- */

static uint32_t test_data_ms;
static uint32_t test_data_at;
static bool test_data_fail;

static bool test_data_start(void)
{
    test_data_at = systime_get_ms();
    return true;
}

static bool test_data_sending(void)
{
    return (systime_get_ms() - test_data_at) < test_data_ms;
}

static bool test_data_failed(void)
{
    return test_data_fail;
}

static void test_data_cancel(void)
{
}

static const radio_data_t TEST_DATA = {test_data_start, test_data_sending, test_data_failed, test_data_cancel};

static void reply_accepted(cli_out_t *out, bool ok)
{
    if (ok) {
        cli_ok(out);
    } else {
        cli_error(out, "refused"); // busy, or not on such a channel
    }
}

// data MS [fail]
static void run_data(cli_args_t *args, cli_out_t *out)
{
    int32_t ms;

    if ((args->count < 1) || (args->count > 2) || ((args->count == 2) && (strcmp(args->word[1], "fail") != 0))) {
        cli_error(out, "args");
        return;
    }
    if (!cli_number(out, args->word[0], 1, 60000, &ms)) {
        return;
    }
    test_data_ms = (uint32_t)ms;
    test_data_fail = (args->count == 2);
    reply_accepted(out, radio_data_send(&TEST_DATA) != 0);
}

/* ---- APRS ---- */

static const uint8_t TEST_FRAME[50] = {[0 ... 49] = 0x7E}; // a test beacon: 400 bits of HDLC flags at 1200 baud

// aprs beacon [FREQ [frame [FLAGS]]]: on the channel, or on FREQ (10 Hz), as aprs.c sends one; "frame": a whole APRS
// frame (aprs_test_frame()) instead of the flags, for the receiver's tests, after FLAGS flags (32, as a beacon)
static void run_aprs_beacon(cli_args_t *args, cli_out_t *out)
{
    int32_t frequency = 0;
    int32_t flags = 32;
    bool frame = (args->count >= 2) && (strcmp(args->word[1], "frame") == 0);

    if ((args->count > 3) || ((args->count >= 2) && !frame)) {
        cli_error(out, "args");
        return;
    }
    if ((args->count >= 1) && !cli_number(out, args->word[0], 0, 0x7FFFFFFF, &frequency)) {
        return;
    }
    if ((args->count == 3) && !cli_number(out, args->word[2], 1, 64, &flags)) {
        return;
    }
    if (frame) {
        const uint8_t *bits;
        uint16_t count = aprs_test_frame((int)flags, &bits);

        reply_accepted(out, radio_aprs_send(bits, count, false, (uint32_t)frequency) != 0);
        return;
    }
    reply_accepted(out, radio_aprs_send(TEST_FRAME, 400, false, (uint32_t)frequency) != 0);
}

// aprs position: an APRS-over-DMR position report on the channel now (the fixed position, to the gateway)
static void run_aprs_position(cli_args_t *args, cli_out_t *out)
{
    uint32_t flags;
    int32_t lat;
    int32_t lon;

    (void)args;
    aprs_debug_status(&flags, &lat, &lon);
    reply_accepted(out, dmr_aprs_send_position(lat, lon, APRS_DMR_SPEED_UNKNOWN, APRS_DMR_COURSE_UNKNOWN,
                                               extra_options_aprs_dmr_gateway(), codeplug_get_dmr_id()));
}

// aprs gateway ID: the APRS-over-DMR gateway's DMR ID (the firmware's own flash block)
static void run_aprs_gateway(cli_args_t *args, cli_out_t *out)
{
    int32_t id;

    if (args->count != 1) {
        cli_error(out, "args");
        return;
    }
    if (cli_number(out, args->word[0], 1, 0xFFFFFF, &id)) {
        extra_options_set_aprs_dmr_gateway((uint32_t)id);
        cli_ok(out);
    }
}

// aprs via afsk|dmr|both
static void run_aprs_via(cli_args_t *args, cli_out_t *out)
{
    static const char *const VIA[] = {"afsk", "dmr", "both"};

    for (uint8_t v = 0; (args->count == 1) && (v < 3); v++) {
        if (strcmp(args->word[0], VIA[v]) == 0) {
            extra_options_set_aprs_via(v);
            cli_ok(out);
            return;
        }
    }
    cli_error(out, "args");
}

// aprs rx on|off: the APRS receiver on any FM channel (on) or only where the channel's configuration wants it (off);
// in RAM (radio.h radio_aprs_receive())
static void run_aprs_rx(cli_args_t *args, cli_out_t *out)
{
    bool on = (args->count == 1) && (strcmp(args->word[0], "on") == 0);

    if ((args->count != 1) || (!on && (strcmp(args->word[0], "off") != 0))) {
        cli_error(out, "args");
        return;
    }
    radio_aprs_receive(RADIO_APRS_RX_CABLE, on);
    cli_ok(out);
}

/* ---- Text messages ---- */

// sms format N: the DMR text messages' format (dmr_sms.h DMR_SMS_x)
static void run_sms_format(cli_args_t *args, cli_out_t *out)
{
    int32_t format;

    if (args->count != 1) {
        cli_error(out, "args");
        return;
    }
    if (cli_number(out, args->word[0], 0, 255, &format)) {
        sms_set_dmr_format((uint8_t)format);
        reply_accepted(out, sms_dmr_format() == format);
    }
}

// sms send ID group|private TEXT...: a text message (UTF-8) on the channel now
static void run_sms_send(cli_args_t *args, cli_out_t *out)
{
    char text[200];
    int32_t id;
    size_t n = 0;

    if ((args->count < 3) || ((strcmp(args->word[1], "group") != 0) && (strcmp(args->word[1], "private") != 0))) {
        cli_error(out, "args");
        return;
    }
    if (!cli_number(out, args->word[0], 1, 0xFFFFFF, &id)) {
        return;
    }
    text[0] = '\0';
    for (int i = 2; i < args->count; i++) { // the words again with a space between
        n += (size_t)snprintf(&text[n], sizeof(text) - n, "%s%s", (i > 2) ? " " : "", args->word[i]);
        if (n >= sizeof(text)) {
            break;
        }
    }
    reply_accepted(out, sms_send((uint32_t)id, strcmp(args->word[1], "group") == 0, "", text));
}

// sms call CALL TEXT...: a text message to a callsign (M17: "-" for all; APRS on an FM channel, #663)
static void run_sms_call(cli_args_t *args, cli_out_t *out)
{
    char text[200];
    size_t n = 0;

    if (args->count < 2) {
        cli_error(out, "args");
        return;
    }
    text[0] = '\0';
    for (int i = 1; i < args->count; i++) {
        n += (size_t)snprintf(&text[n], sizeof(text) - n, "%s%s", (i > 1) ? " " : "", args->word[i]);
        if (n >= sizeof(text)) {
            break;
        }
    }
    reply_accepted(out, sms_send(0, false, strcmp(args->word[0], "-") ? args->word[0] : "", text));
}

/* ---- SSB (test) ---- */

// ssb tone HZ1 HZ2 usb|lsb PEAK: while transmitting FM (ptt on) it goes on as SSB of one tone (HZ2 0) or two, the
// envelope's peak PEAK % of the PA curve's top (ssb_tx.c); refused: not transmitting, already on
static void run_ssb_tone(cli_args_t *args, cli_out_t *out)
{
    int32_t hz1;
    int32_t hz2;
    int32_t peak;

    if (args->count != 4) {
        cli_error(out, "args");
        return;
    }
    if (!cli_number(out, args->word[0], 50, 3500, &hz1) || !cli_number(out, args->word[1], 0, 3500, &hz2)) {
        return;
    }
    bool lsb = (strcmp(args->word[2], "lsb") == 0);
    if (!lsb && (strcmp(args->word[2], "usb") != 0)) {
        cli_error(out, "%s", args->word[2]);
        return;
    }
    if (!cli_number(out, args->word[3], 1, 100, &peak)) {
        return;
    }
    ssb_tx_test_t test = {(uint16_t)hz1, (uint16_t)hz2, lsb, (uint16_t)((peak * 32767) / 100), 0, 0, 0};
    reply_accepted(out, radio_ssb_test(&test));
}

// ssb env LO HI HZ: the PA test, while transmitting FM: the frequency fixed, the PA drive a square wave between LO
// and HI at HZ (the bias line's step response on a receiver)
static void run_ssb_env(cli_args_t *args, cli_out_t *out)
{
    int32_t lo;
    int32_t hi;
    int32_t hz;

    if (args->count != 3) {
        cli_error(out, "args");
        return;
    }
    if (!cli_number(out, args->word[0], 0, 4095, &lo) || !cli_number(out, args->word[1], 1, 4095, &hi) ||
        !cli_number(out, args->word[2], 1, 3500, &hz)) {
        return;
    }
    ssb_tx_test_t test = {(uint16_t)hz, 0, false, 0, (uint16_t)lo, (uint16_t)hi, 0};
    reply_accepted(out, radio_ssb_test(&test));
}

// ssb wave usb|lsb PEAK: while transmitting FM, two synthetic vowels through the mic's path (FIR, AGC) as SSB, the
// envelope's peak PEAK % (the distortion measured against their known lines)
static void run_ssb_wave(cli_args_t *args, cli_out_t *out)
{
    int32_t peak;

    if (args->count != 2) {
        cli_error(out, "args");
        return;
    }
    bool lsb = (strcmp(args->word[0], "lsb") == 0);
    if (!lsb && (strcmp(args->word[0], "usb") != 0)) {
        cli_error(out, "%s", args->word[0]);
        return;
    }
    if (!cli_number(out, args->word[1], 1, 100, &peak)) {
        return;
    }
    ssb_tx_test_t test = {0};
    test.lsb = lsb;
    test.peak = (uint16_t)((peak * 32767) / 100);
    test.mic = true;
    test.wave = true;
    reply_accepted(out, radio_ssb_test(&test));
}

// ssb fm HZ AMP DRIVE: the FM path test, while transmitting FM: the TX RAM a sine of AMP units at HZ plus 1000 and
// 1250 Hz at AMP / 4 (references), the PA drive fixed at DRIVE
static void run_ssb_fm(cli_args_t *args, cli_out_t *out)
{
    int32_t hz;
    int32_t amp;
    int32_t drive;

    if (args->count != 3) {
        cli_error(out, "args");
        return;
    }
    if (!cli_number(out, args->word[0], 1, 3500, &hz) || !cli_number(out, args->word[1], 1, 5000, &amp) ||
        !cli_number(out, args->word[2], 1, 4095, &drive)) {
        return;
    }
    ssb_tx_test_t test = {0};
    test.tone1_hz = (uint16_t)hz;
    test.fm_amp = (uint16_t)amp;
    test.env_hi = (uint16_t)drive;
    reply_accepted(out, radio_ssb_test(&test));
}

// ssb off: back to FM (the PTT released does it too)
static void run_ssb_off(cli_args_t *args, cli_out_t *out)
{
    if (args->count != 0) {
        cli_error(out, "args");
        return;
    }
    radio_ssb_test(NULL);
    cli_ok(out);
}

// spectrum FIRST STEP COUNT SETTLE: the receiver swept (radio_sweep_start(), 10 Hz units, SETTLE ms on each point) on
// the analog channel there is; spectrum read: passes=, signal= (a hex byte per point, the raw RSSI); spectrum off
static void run_spectrum(cli_args_t *args, cli_out_t *out)
{
    static uint16_t count;

    if ((args->count == 1) && (strcmp(args->word[0], "off") == 0)) {
        radio_sweep_stop();
        cli_ok(out);
        return;
    }
    if ((args->count == 1) && (strcmp(args->word[0], "read") == 0)) {
        uint8_t signals[RADIO_SWEEP_MAX];
        char hex[(2 * RADIO_SWEEP_MAX) + 1];
        uint32_t passes = radio_sweep_read(signals, count);

        for (uint16_t i = 0; i < count; i++) {
            snprintf(&hex[2 * i], 3, "%02x", signals[i]);
        }
        hex[2 * count] = 0;
        cli_put(out, "passes", "%lu", (unsigned long)passes);
        cli_put(out, "signal", "%s", hex);
        return;
    }
    uint32_t first;
    int32_t step;
    int32_t n;
    int32_t settle;

    if ((args->count != 4) || !cli_unsigned(out, args->word[0], 1, 200000000, &first) ||
        !cli_number(out, args->word[1], 1, 10000000, &step) ||
        !cli_number(out, args->word[2], 2, RADIO_SWEEP_MAX, &n) || !cli_number(out, args->word[3], 1, 200, &settle)) {
        if (args->count != 4) {
            cli_error(out, "args");
        }
        return;
    }
    count = (uint16_t)n;
    radio_sweep_t sweep = {first, (uint32_t)step, count, count, (uint8_t)settle, 1, false, 0};

    reply_accepted(out, radio_sweep_start(&sweep, 0));
}

/* ---- SSTV (#662) ---- */

// sstv rx on|off: the SSTV receiver on (any FM channel: the APRS receiver's recording) or off; in RAM
static void run_sstv_rx(cli_args_t *args, cli_out_t *out)
{
    bool on = (args->count == 1) && (strcmp(args->word[0], "on") == 0);

    if ((args->count != 1) || (!on && (strcmp(args->word[0], "off") != 0))) {
        cli_error(out, "args");
        return;
    }
    sstv_rx_want(SSTV_RX_WHO_CABLE, on);
    cli_ok(out);
}

// sstv send rx|tx: the image of that slot sent on the FM channel now (keys up); sstv stop: the sending ended
static void run_sstv_send(cli_args_t *args, cli_out_t *out)
{
    bool rx = (args->count == 1) && (strcmp(args->word[0], "rx") == 0);

    if ((args->count != 1) || (!rx && (strcmp(args->word[0], "tx") != 0))) {
        cli_error(out, "args");
        return;
    }
    reply_accepted(out, sstv_tx_send(rx ? SSTV_SLOT_RX : SSTV_SLOT_TX));
}

static void run_sstv_stop(cli_args_t *args, cli_out_t *out)
{
    (void)args;
    sstv_tx_cancel();
    cli_ok(out);
}

// sstv uplink FREQ: while sending, the carrier moved to FREQ (10 Hz), as the satellite page's Doppler does it
static void run_sstv_uplink(cli_args_t *args, cli_out_t *out)
{
    char *end;
    unsigned long freq;

    if (args->count != 1) {
        cli_error(out, "args");
        return;
    }
    freq = strtoul(args->word[0], &end, 10);
    if ((*end != '\0') || (freq == 0)) {
        cli_error(out, args->word[0]);
        return;
    }
    radio_tx_retune((uint32_t)freq);
    cli_ok(out);
}

const cli_command_t cli_radio_commands[] = {
    {"aprs beacon", "", run_aprs_beacon},
    {"aprs position", "", run_aprs_position},
    {"aprs gateway", "", run_aprs_gateway},
    {"aprs via", "", run_aprs_via},
    {"aprs rx", "", run_aprs_rx},
    {"sms format", "", run_sms_format},
    {"sms send", "", run_sms_send},
    {"sms call", "", run_sms_call},
    {"data", "", run_data},
    {"ssb tone", "", run_ssb_tone},
    {"ssb env", "", run_ssb_env},
    {"ssb wave", "", run_ssb_wave},
    {"ssb fm", "", run_ssb_fm},
    {"ssb off", "", run_ssb_off},
    {"spectrum", "", run_spectrum},
    {"sstv rx", "", run_sstv_rx},
    {"sstv send", "", run_sstv_send},
    {"sstv stop", "", run_sstv_stop},
    {"sstv uplink", "", run_sstv_uplink},
    {NULL, NULL, NULL},
};
