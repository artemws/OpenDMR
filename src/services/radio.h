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

#ifndef DM32_RADIO_H
#define DM32_RADIO_H

#include <stdbool.h>
#include <stdint.h>
#include "codeplug.h"

/* The radio, for the application (the screens, scan and the dual watch, APRS, the hotspot): it receives on the
   channel it is given and transmits on it when asked. A task of its own owns the chips and decides (radio_fsm.h):
   every function here only records what is asked and returns at once; what came of a beacon or a data burst is asked
   with radio_result(). The UI hears of the signal's changes through UI_DATA_SIGNAL events. The firmware's lower
   services (the DMR engine, P25, NXDN, the sounds, the input) use radio_hooks.h. */

void radio_init(void);  // before the scheduler: the chips set up, the receiver off
void radio_start(void); // the radio task

/* The channel */

// The channel to receive and transmit on (copied); the same channel again changes nothing. NULL: none (muted)
void radio_set_channel(const codeplug_channel_t *channel);
bool radio_get_channel(codeplug_channel_t *channel); // the channel given; false: none
void radio_retune(void); // the channel tuned again (a new frequency correction, freq_cal.h)
// The auto sleep (app/sleep.c): the receiver off (no channel tuned, nothing transmitted), the channel given since kept;
// awake again: tuned to it
void radio_sleep(bool on);
uint32_t radio_rx_frequency(void);                   // 0: no channel
uint32_t radio_tx_frequency(void); // transmitting: the frequency on the air (10 Hz); 0: not transmitting
// Transmitting FM: the carrier moved to frequency (10 Hz) without ending the transmission (a satellite's uplink
// Doppler while an SSTV image goes; the channel itself can't change until the transmission ends). Within
// RADIO_TX_RETUNE_MAX of the channel's; done by the radio task, the carrier drops some 0.35 ms
#define RADIO_TX_RETUNE_MAX 5000 // 50 kHz
void radio_tx_retune(uint32_t frequency);
int radio_band_of(uint32_t frequency); // the band of the settings' squelch defaults: 0 VHF, 1 220 MHz, 2 UHF
// P25 trunk following: on a P25 control channel (codeplug_channel_p25_trunk()), not scanning (the dual watch may).
// Retunes are applied by the radio task.
bool radio_p25_follow_allowed(void);
bool radio_p25_follow_frequency(uint32_t frequency);

/* Transmitting with the PTT */

typedef enum {
    RADIO_TX_OK,
    RADIO_TX_NO_CHANNEL,
    RADIO_TX_RX_ONLY,
    RADIO_TX_RX_MODE,     // AM, USB, LSB, TETRA: receive only
    RADIO_TX_OUT_OF_BAND, // not a frequency of the radio, or out of the band limits of the settings
    RADIO_TX_RF_NO_LOCK,  // the FD6818's synthesizer didn't lock at power on (trx_locked()): no transmitting
    RADIO_TX_NO_CALLSIGN, // M17, YSF, D-STAR: the radio name, sent as the callsign, has no letter or digit
    RADIO_TX_NO_FWDATA,   // a digital mode without the firmware data (fwdata.h): no codec to send the voice
} radio_tx_check_t;

radio_tx_check_t radio_tx_check(void); // can the channel given transmit (the transmit screen shows why not)
// The PTT's level: transmitting while it is on, if the channel can (the radio checks it, and refuses otherwise)
void radio_transmit(bool on);
struct ssb_tx_test;
bool radio_ssb_test(const struct ssb_tx_test *test); // ssb_tx.h: an FM transmission goes on as SSB; NULL: back to FM
// FM transmitting: the baseband's TX RAM modulates instead of the mic (sstv_tx.c); false: not transmitting FM
bool radio_fm_baseband(bool on);
void radio_transmit_plain(void); // FM without the start / end tones and MDC1200 (DTMF); radio_transmit(false) ends
// FM transmitting: a tone (1750 Hz) or DTMF instead of the mic; 0, 0: the mic again
void radio_tx_signal(uint16_t hz1, uint16_t hz2);
#define RADIO_TX_SILENT 0xFFFF // hz1: no tone and no mic (the gaps of the hotspot's CW ID)
bool radio_is_transmitting(void);

/* Requests: an APRS beacon, a data burst. Each returns its id (0: refused at once); radio_result() then tells what
   came of it. One of each kind at a time; the PTT and a channel change win over them. */

typedef uint16_t radio_request_t;

typedef enum {
    RADIO_PENDING,   // not done yet
    RADIO_SENT,
    RADIO_REFUSED,   // the channel can't (receive only, the mode, the band), or it changed since the request
    RADIO_BUSY,      // the channel stayed busy
    RADIO_ABANDONED, // given up for the PTT or another channel
    RADIO_FAILED,    // a fault while sending; also the result of an old request (another one since)
} radio_result_t;

radio_result_t radio_result(radio_request_t request);

// An APRS frame (aprs.c: the AX.25 frame as NRZI bits, bit 0 of byte 0 first) as AFSK. frequency 0: on the channel
// (an FM channel); else on that frequency (10 Hz units) from a channel in any mode: FM there for the frame, then back
// (the channel shown unchanged). After a free channel (up to 2 s; 0.4 s when it left a DMR / P25 / NXDN channel).
// Refused at once while transmitting, scanning, in hotspot mode, on a receive only channel, on a frequency the radio
// can't transmit on, or with a frame still in progress. The bits stay in use until the result isn't RADIO_PENDING.
radio_request_t radio_aprs_send(const uint8_t *bits, uint16_t bit_count, bool baud300, uint32_t frequency);

// The APRS receiver (#366, aprs_radio.c) runs on an FM channel whose APRS configuration beacons on the channel itself
// (its frequency 0 or the channel's receive frequency), and on any FM channel while asked here: who
// RADIO_APRS_RX_CABLE (the cable's "aprs rx on", in RAM), RADIO_APRS_RX_SATELLITE (the satellite screen: a
// configuration named as the satellite), RADIO_APRS_RX_SSTV (the SSTV receiver asked, sstv_rx.h). Not while
// transmitting or scanning. The speaker gets the audio through the baseband meanwhile.
#define RADIO_APRS_RX_CABLE     0x01
#define RADIO_APRS_RX_SATELLITE 0x02
#define RADIO_APRS_RX_SSTV      0x04
void radio_aprs_receive(uint8_t who, bool on);

// A data burst on the DMR channel (APRS over DMR: an LRRP report). The caller's functions drive the DMR engine; the
// radio calls them in its task, after a free channel (up to 2 s), with the power, the red LED and the transmitting
// state set. The PTT pressed during the burst waits for it.
typedef struct {
    bool (*start)(void);   // hand the burst to the engine; false: it couldn't (RADIO_FAILED)
    bool (*sending)(void); // still being sent
    bool (*failed)(void);  // the engine gave up (a repeater that didn't wake, an engine reset)
    void (*cancel)(void);  // abort it, the engine's data state cleared (after a failure, or 5 s without the end)
} radio_data_t;

// Refused at once: not a DMR channel, receive only, out of band, transmitting, scanning, hotspot, a burst in
// progress. burst stays in use until the result isn't RADIO_PENDING.
radio_request_t radio_data_send(const radio_data_t *burst);

/* Receiving */

bool radio_has_carrier(void);  // FM: a carrier (the noise squelch open)
bool radio_audio_heard(void);  // a received signal plays (FM squelch and tone, or DMR audio)
bool radio_is_receiving(void); // the squelch open or a digital call heard (the screens' green line, S meter)
#define RADIO_QUIET_MS 3000     // a pause between the overs of a QSO is shorter
bool radio_channel_busy(void);  // received audio, or on a digital channel any signal (-105 dBm, any CC / TS)
bool radio_channel_quiet(void); // not busy for RADIO_QUIET_MS (a UI_DATA_SIGNAL when it becomes true)
uint8_t radio_signal(void);    // RSSI, averaged for showing (dBm = value - 177 on VHF, - 167 on UHF)
int radio_signal_dbm(void);
uint8_t radio_signal_raw(void); // the last reading (the RSSI screen)
uint8_t radio_noise(void);      // the last noise reading (the RSSI screen)
// The monitor (#313): an analog channel's squelch held open, CTCSS / DCS not checked, while the radio is on this
// channel's RX frequency and mode (the dual watch then stays on that path: it is always heard). Off (NULL) by itself
// when another frequency or mode is asked for (radio_set_channel()), at the PTT, or when a scan starts
void radio_monitor(const codeplug_channel_t *channel);
bool radio_monitoring(void);
bool radio_monitoring_channel(const codeplug_channel_t *channel); // on, for this channel's frequency and mode

/* Scanning (scan.c, the dual watch) */

void radio_set_scanning(bool on); // scanning: no receive beeps, no beacons or bursts (but the dual watch's: on the
                                  // selected path), fast readings on DMR
bool radio_is_scanning(void);
// The scan is the dual watch's: P25 trunk following allowed in it (radio_p25_follow_allowed())
void radio_set_dual_watch(bool on);
// The dual watch stays on the path it is on (a signal there, the hang after it): the APRS receiver may start (#541)
void radio_set_dual_watch_held(bool held);
bool radio_is_dual_watch(void);
// The radio is on the selected path (the PTT's) and settled there: the dual watch tells, each tick (#686)
void radio_set_dual_watch_on_selected(bool on);
bool radio_dual_watch_on_selected(void);
// An APRS beacon wants the selected path: the dual watch goes there and stays while asked (aprs.c, #686)
void radio_dual_watch_hold_selected(bool hold);
bool radio_dual_watch_holding(void);
// Scanning a digital channel: the strongest reading since the last retune settled, and how many (0: none yet)
uint8_t radio_scan_peak(uint16_t *samples);

// The sweep (radio_sweep.c, #576): on an analog channel (the screen sets one: an FM copy) the receiver steps over count
// points from first, step apart (10 Hz), settle_ms on each, round and round from point from, the way of direction;
// each point's signal reading (the raw RSSI, as radio_signal_raw()) into bins (the strongest in each, this pass).
// trigger: a point over the floor and not under threshold_dbm (0: none) stops it there (radio_sweep_found()). stop:
// back on the channel's frequency
#define RADIO_SWEEP_MAX 160
// The 8.33 kHz step (aviation, #636): 25 kHz in three, not a fixed step. A frequency (10 Hz) comes from its channel
// number, so stepping doesn't drift (a fixed 833 drifts 7.6 kHz from 118 to 137 MHz): 0, 833, 1667, 2500 ...
#define RADIO_STEP_8K33 833

static inline uint32_t radio_8k33_number(uint32_t frequency)
{
    return ((frequency * 3U) + 1250U) / 2500U; // the nearest channel
}

static inline uint32_t radio_8k33_frequency(uint32_t number)
{
    return ((number * 2500U) + 1U) / 3U;
}

typedef struct {
    uint32_t first; // with step RADIO_STEP_8K33: on a channel
    uint32_t step;
    uint32_t count;
    uint16_t bins; // 2 .. RADIO_SWEEP_MAX
    uint8_t settle_ms;
    int8_t direction; // 1 up, -1 down
    bool trigger;
    int16_t threshold_dbm;
} radio_sweep_t;
bool radio_sweep_start(const radio_sweep_t *sweep, uint32_t from); // the same row again: its readings kept
void radio_sweep_stop(void);
uint32_t radio_sweep_read(uint8_t *out, uint16_t count); // the bins; returns the passes done
bool radio_sweep_found(uint32_t *frequency);             // once: the trigger stopped it at frequency
uint32_t radio_sweep_position(void);                     // the frequency tuned now
uint32_t radio_sweep_peak(uint16_t bin); // where a bin's reading was (its strongest point); 0: none yet

// Frequency detection (radio_detect.c, #685): a transmitter nearby, on any frequency, while the screen's channel is
// set and receiving (an FM channel to hunt on); once found the screen sets a channel on its frequency: an analog one
// gets its tone. Its signal gone: hunting again
typedef struct {
    uint32_t seq;       // +1 at each transmitter found
    bool hunting;       // looking for one (the last found kept)
    uint32_t frequency; // 10 Hz, as the chip counted it (not rounded); 0: none yet
    uint16_t tone;      // its CTCSS tone (a standard one) or DCS code (tones.h); CODEPLUG_CSS_NONE: none (yet)
} radio_detect_t;
void radio_detect_start(void);
void radio_detect_stop(void);
void radio_detect_read(radio_detect_t *out);

#endif
