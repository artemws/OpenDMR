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
 * OpenDMR, service: the prompt FIFO's one writer (voice_play.h): the software receivers' decoded voice (NXDN, M17, DMR)
 * and the beeps (sound.c) mixed into it; the audio path and the amplifier switched here only.
 *
 * The task, every tick (1 ms): off until a source wants the speaker: a call begun (voice_play_prepare()) or enough
 * frames queued (start frames, start_ms after the call's first: they come with a jitter of the recording's 16 ms
 * quarters), or a beep (voice_play_beep_begin()). Then the speaker on as a beep always turned it on: the audio switch
 * to the baseband and the prompt path, silence for PATH_SETTLE_MS, the amplifier (the voice's with the green LED, a
 * beep's without), silence for AMP_START_MS while it starts. Then one block (16 samples: twice real time) a tick while
 * the FIFO has room: the voice's next 16 samples (silence before they are enough, or when they ran out) plus the
 * beep's; one source alone goes as it is. One block only: the FIFO's full flag comes late, several at once overran it
 * and samples were lost (heard as the voice shaking, as pops; NXDN and M17 both, 2026-11). No source left (the call over
 * and played out, the beep done): the amplifier off first, AMP_STOP_MS, then the path back. All at once (path and
 * amplifier together) the amplifier caught the switching: a pop at each call's start (2026-11-20).
 *
 * The beeps wrote into the FIFO themselves before and switched the path on and off on their own: while a DMR, NXDN or
 * M17 call played, a key beep broke the voice up and switched the path off at its end, the rest of the call silent
 * (#107, 2026-11-21).
 *
 * The prompt path reaches the modulation: while the software transmitter sends (p25_phy_tx_active(): DMR, P25, NXDN,
 * YSF, M17, D-STAR) the speaker's samples ride on its 4FSK. Measured 2026-12-16 through a hotspot, a 1.2 s melody in a
 * 5 s DMR transmission: BER 0.4 % without, 2.4 - 2.9 % with it, 0.3 - 0.5 % at 1/32 of its level; the 50 ms start beep
 * over the first bursts: the voice header lost (late entry). The CPU-fed speaker buffer (AUDIO_CONTROL bit 5) is worse:
 * the hotspot lost the call (BER 5 - 11 %). So while it sends the path is closed (gated): the prompt path off, nothing
 * into the FIFO, a beep's blocks dropped at their pace (not played late), the voice's too. A beep wanted with a
 * transmission plays before it (the DMR start beep: tx_screen.c, dmr_soft.c), sound_is_playing() until it is out of
 * the FIFO (voice_play_beep_busy()). FM transmits through the chip's own modulator: not gated.
 */

#include <string.h>

#include "FreeRTOS.h"
#include "task.h"
#include "leds.h"
#include "modem.h"
#include "p25_phy.h"
#include "p25_radio.h"
#include "radio.h"
#include "radio_hooks.h"
#include "voice_play.h"
#include "settings.h"

#define PATH_SETTLE_MS 10 // the audio path switched, silence into the FIFO, before the amplifier goes on
#define AMP_START_MS   10 // the amplifier on before the sound: it plays at once (measured 2026-12-09: a 600 ms
                          // tone whole and as loud with 0 - 75 ms; its switch-on click the same with any). Was 75
                          // (DELAYED_BEEP_DURATION_MS): the voice piled up meanwhile, the whole call that much later
#define AMP_STOP_MS    20 // the amplifier off, before the audio path switches back
#define BLOCK          (MODEM_BEEP_BLOCK / 2) // samples a block
#define FIFO_MS        10 // a block written plays out of the FIFO within this (it holds 8 ms)

enum { OFF, PATH, AMP, PLAY, STOP }; // the task's states

// The receive AGC (settings.dmr_rx_agc, Sound options' Rx AGC) on the software receivers' voice (YSF, D-STAR, M17,
// NXDN, software DMR), as DMR's (dmr_sound.c refill()) with its numbers: per span of 80 samples (DMR's buffer) its
// peak, the average of the peaks louder than a kerchunk over AGC_WINDOW spans; every AGC_EVERY spans the gain makes
// that average the default peak, times the setting's factor, at most AGC_GAIN_MAX; a block that would go past
// AGC_CLIP gets less gain at once. Back to the default at each call. DMR's (dmr_sound.c) has the same numbers.
#define AGC_SPAN         80
#define AGC_DEFAULT_PEAK 2000
#define AGC_WINDOW       30 // 0.3 s (DMR's was 100, 1 s: too slow to follow a new talker)
#define AGC_KERCHUNK     200
#define AGC_EVERY        4     // 40 ms
#define AGC_CLIP         30000 // the attack: a block whose peak the gain would take past it gets less at once
#define AGC_GAIN_MAX     32
#define AGC_GAIN_ONE     256 // the gain in 1 / 256
#define AGC_SETTINGS     8
static const uint8_t agc_factors[AGC_SETTINGS] = {1, 2, 4, 8, 16, 32, 64, 128};
static int32_t agc_average; // x AGC_WINDOW
static int32_t agc_gain;
static int32_t agc_peak; // of the span going on
static uint32_t agc_samples, agc_spans;

static int32_t agc_gain_of(uint8_t agc)
{
    int32_t g = ((AGC_DEFAULT_PEAK * AGC_WINDOW * AGC_GAIN_ONE) / agc_average) * agc_factors[agc - 1];
    return (g > (AGC_GAIN_MAX * AGC_GAIN_ONE)) ? (AGC_GAIN_MAX * AGC_GAIN_ONE) : g;
}

static void agc_reset(void)
{
    uint8_t agc = settings.dmr_rx_agc;

    agc_average = AGC_DEFAULT_PEAK * AGC_WINDOW;
    agc_gain = ((agc != 0) && (agc <= AGC_SETTINGS)) ? agc_gain_of(agc) : AGC_GAIN_ONE;
    agc_peak = 0;
    agc_samples = 0;
    agc_spans = 0;
}

static void agc_block(int16_t *x, int n)
{
    uint8_t agc = settings.dmr_rx_agc;
    bool on = (agc != 0) && (agc <= AGC_SETTINGS);

    if (on) { // the attack, before the block is played
        int32_t top = 0;
        for (int i = 0; i < n; i++) {
            int32_t m = (x[i] < 0) ? -(int32_t)x[i] : x[i];
            top = (m > top) ? m : top;
        }
        if ((top > 0) && (((top * agc_gain) / AGC_GAIN_ONE) > AGC_CLIP)) {
            agc_gain = (AGC_CLIP * AGC_GAIN_ONE) / top;
        }
    }
    for (int i = 0; i < n; i++) {
        int32_t s = x[i];
        int32_t m = (s < 0) ? -s : s;
        if (m > agc_peak) {
            agc_peak = m;
        }
        if (on) {
            s = (s * agc_gain) / AGC_GAIN_ONE;
            x[i] = (int16_t)((s > 32767) ? 32767 : ((s < -32768) ? -32768 : s));
        }
    }
    agc_samples += (uint32_t)n;
    if (agc_samples < AGC_SPAN) {
        return;
    }
    agc_samples = 0;
    if (agc_peak > AGC_KERCHUNK) {
        agc_average += agc_peak - (agc_average / AGC_WINDOW);
    }
    agc_peak = 0;
    agc_spans++;
    if (on && ((agc_spans % AGC_EVERY) == 0) && (agc_average > 0)) {
        agc_gain = agc_gain_of(agc);
    }
}

static StaticTask_t feed_tcb;
static StackType_t feed_stack[192];
static TaskHandle_t feeder;

// the voice: a receiver's queue
static voice_play_cfg_t cfg;
static volatile bool enabled;             // a receiver's playback allowed
static volatile bool wanted;              // enough queued: play (until the call's end)
static volatile bool call_on;             // a call begun (voice_play_prepare()): the speaker on, waiting for its voice
static volatile bool have_first;          // the call's first frame queued, at first_at
static volatile TickType_t first_at;
static volatile uint32_t pcm_in, pcm_out; // frames put in / taken out (the task's)
static uint32_t pcm_pos;                  // samples of frames[pcm_out] already in the FIFO (the task's)
static uint32_t frame_samples;            // cfg.frame_samples, VOICE_PLAY_SAMPLES for 0
static bool voice_out;                    // the voice playing: its queue played out after the call's end
static bool in_underrun;                  // the delay log: an underrun going on
static bool first_block;                  // the delay log (p25_radio.c): the first voice block not yet written

// a beep (sound.c): on from voice_play_beep_begin() to _end(), its blocks queued ahead. One slot only, the beep had
// 2 ms holes of silence (heard as noise at its edges) whenever the sound task came late: in DMR the software receiver's
// task has its priority (2026-11-21, 0.8.0). Writing into the FIFO itself (0.7.0) the FIFO's 4-8 ms covered that.
#define BEEP_BLOCKS 8 // 16 ms
static volatile bool beep_on;
static int16_t beep[BEEP_BLOCKS][BLOCK];
static volatile uint32_t beep_in, beep_out; // blocks put / taken
static volatile TickType_t beep_last;       // a beep's last block into the FIFO

static bool gated;     // the software transmitter sends: the prompt path closed (above)
static bool path_on;   // the audio path on (path())
static bool prompt_on; // the prompt path (AUDIO_CONTROL bit 7) on

static volatile uint32_t loops; // the task's rounds (voice_play_stop() waits for them)
static volatile int state;      // OFF ... STOP
static TickType_t since;
static bool voice_amp, beep_amp;

// the prompt path: on with the audio path, unless gated
static void prompt(bool on)
{
    if (on != prompt_on) {
        prompt_on = on;
        modem_beep(on);
    }
}

// the audio switch and the prompt path
static void path(bool on)
{
    path_on = on;
    if (on) {
        radio_beep_path(true);
        prompt(!gated);
    } else {
        prompt(false);
        radio_beep_path(false);
    }
}

// the amplifier: the voice's (with the LED) and a beep's, either keeps it on
static void amps(bool voice, bool b)
{
    if (voice != voice_amp) {
        voice_amp = voice;
        radio_dmr_audio(voice);
        leds_green(voice);
    }
    if (b != beep_amp) {
        beep_amp = b;
        radio_beep_amp(b);
    }
}

// a new state from now
static void go(int next)
{
    state = next;
    since = xTaskGetTickCount();
}

static bool waited(uint32_t ms)
{
    return (xTaskGetTickCount() - since) >= pdMS_TO_TICKS(ms);
}

static void count(volatile uint32_t *counter)
{
    if (counter) {
        (*counter)++;
    }
}

// the voice's next 16 samples into x; false: none now (silence)
static bool voice_block(int16_t *x)
{
    if (!enabled || !voice_out) {
        return false;
    }
    if (pcm_in == pcm_out) {
        if (wanted) { // out of voice, the call going on
            if (!in_underrun) {
                in_underrun = true;
                p25_ev_log(53, (uint16_t)pcm_out); // the delay log (p25_radio.c): out of voice (arg: frames played)
            }
            count(cfg.underruns);
        }
        return false;
    }
    if (first_block) {
        first_block = false;
        p25_ev_log(52, (uint16_t)(pcm_in - pcm_out)); // the first voice to the speaker (arg: queued)
    }
    in_underrun = false;
    const int16_t *frame = &cfg.frames[((pcm_out % cfg.count) * frame_samples) + pcm_pos];
    memcpy(x, frame, sizeof(int16_t) * BLOCK);
    if (cfg.tap) {
        cfg.tap(frame, BLOCK);
    }
    if (cfg.agc) {
        agc_block(x, BLOCK); // after the tap: what it records stays as decoded
    }
    count(cfg.writes);
    pcm_pos += BLOCK;
    if (pcm_pos >= frame_samples) {
        pcm_pos = 0;
        pcm_out++;
    }
    return true;
}

// a block into the FIFO if it has room: silence, or (playing) the voice plus the beep. Gated: none, the voice's and
// the beep's blocks dropped, one a tick as they would play
static void write_block(bool play)
{
    if (gated) {
        int16_t x[BLOCK];
        if (play) {
            (void)voice_block(x);
            if (beep_in != beep_out) {
                beep_out++;
            }
        }
        return;
    }
    if (modem_beep_fifo_full()) {
        return;
    }
    int16_t x[BLOCK];
    // squelch_amp (APRS channels): the samples come all the time, the squelch's noise too; taken from the queue (its
    // timing kept) but mixed only while the squelch has the speaker on: a beep with it closed played that noise (#561)
    bool voice = play && voice_block(x) && (!cfg.squelch_amp || radio_audio_heard());
    bool b = play && (beep_in != beep_out);
    const int16_t *bx = beep[beep_out % BEEP_BLOCKS];
    uint8_t block[MODEM_BEEP_BLOCK];
    for (int i = 0; i < BLOCK; i++) {
        int32_t v = (voice ? x[i] : 0) + (b ? bx[i] : 0);
        int16_t s = (int16_t)((v > 32767) ? 32767 : (v < -32768) ? -32768 : v);
        block[2 * i] = (uint8_t)s; // low byte first
        block[2 * i + 1] = (uint8_t)((uint16_t)s >> 8);
    }
    if (b) {
        beep_out++;
    }
    modem_beep_write(block);
    if (b) {
        beep_last = xTaskGetTickCount();
    }
}

static void feed_task(void *arg)
{
    (void)arg;
    for (;;) {
        vTaskDelay(1);
        loops++;
        bool g = p25_phy_tx_active();
        if (g != gated) {
            gated = g;
            prompt(path_on && !g);
        }
        if (enabled && !wanted && have_first && ((pcm_in - pcm_out) >= cfg.start) &&
            ((xTaskGetTickCount() - first_at) >= pdMS_TO_TICKS(cfg.start_ms))) {
            p25_ev_log(50, (uint16_t)(pcm_in - pcm_out)); // the delay log (p25_radio.c): enough queued
            wanted = true;
        }
        if (!enabled) {
            voice_out = false;
        }
        // the sources wanting the speaker: the voice (a call on, its queue to play out), a beep
        bool want_voice = enabled && (wanted || call_on || (voice_out && (pcm_in != pcm_out)));
        bool want_beep = beep_on || (beep_in != beep_out);
        switch (state) {
        case OFF:
            if (want_voice || want_beep) {
                path(true);
                go(PATH);
            }
            break;
        case PATH: // the path settling
            write_block(false);
            if (waited(PATH_SETTLE_MS)) {
                p25_ev_log(51, (uint16_t)(pcm_in - pcm_out)); // the amplifier on (arg: frames queued)
                amps(want_voice && !cfg.squelch_amp, want_beep);
                go(AMP);
            }
            break;
        case AMP: // the amplifier starting
            write_block(false);
            if (waited(AMP_START_MS)) {
                go(PLAY);
            }
            break;
        case PLAY:
            if (!want_voice && !want_beep) { // all done: the amplifier off, then the path back
                amps(false, false);
                go(STOP);
                break;
            }
            if (!want_voice) { // played out (a beep goes on): the next call's voice waits for enough again
                voice_out = false;
            } else if (wanted && !voice_out) { // the voice begins (the amplifier on already)
                voice_out = true;
                first_block = true;
                agc_reset();
            }
            amps(want_voice && !cfg.squelch_amp, want_beep);
            write_block(true);
            break;
        default: // STOP: the amplifier off, then the path back
            if (waited(AMP_STOP_MS)) {
                path(false);
                pcm_pos = 0;
                voice_out = false;
                if (!enabled) {
                    pcm_out = pcm_in;
                }
                state = OFF;
            }
            break;
        }
    }
}

static void task_start(void)
{
    if (!feeder) {
        feeder = xTaskCreateStatic(feed_task, "voice", sizeof(feed_stack) / sizeof(feed_stack[0]), NULL,
                                   tskIDLE_PRIORITY + 4, feed_stack, &feed_tcb);
    }
}

void voice_play_start(const voice_play_cfg_t *c)
{
    task_start();
    voice_play_stop();
    cfg = *c;
    frame_samples = cfg.frame_samples ? cfg.frame_samples : VOICE_PLAY_SAMPLES;
    pcm_in = pcm_out = 0;
    pcm_pos = 0;
    wanted = false;
    call_on = false;
    have_first = false;
    enabled = true;
}

// The voice off, the task done with the receiver's frames (two of its rounds) before their RAM is another's; a beep
// going on keeps the speaker (the path and the amplifier are the task's)
void voice_play_stop(void)
{
    enabled = false;
    wanted = false;
    call_on = false;
    have_first = false;
    if (feeder) {
        uint32_t n = loops;
        while ((uint32_t)(loops - n) < 2) {
            vTaskDelay(1);
        }
    }
    pcm_out = pcm_in;
}

int16_t *voice_play_frame(void)
{
    if (!enabled || ((pcm_in - pcm_out) >= cfg.count)) {
        return NULL;
    }
    return &cfg.frames[(pcm_in % cfg.count) * frame_samples];
}

uint32_t voice_play_queued_samples(void)
{
    uint32_t frames = pcm_in - pcm_out;
    uint32_t pos = pcm_pos;

    return (frames == 0) ? 0 : ((frames * frame_samples) - ((pos < frame_samples) ? pos : 0));
}

void voice_play_prepare(void)
{
    call_on = true;
}

void voice_play_put(void)
{
    pcm_in++;
    if (!have_first) { // the call's first frame: the task starts the playback once enough came (start, start_ms)
        first_at = xTaskGetTickCount();
        have_first = true;
    }
}

void voice_play_end(void)
{
    wanted = false;
    call_on = false;
    have_first = false;
}

bool voice_play_idle(void)
{
    return state == OFF;
}

voice_play_dbg_t voice_play_dbg(void)
{
    voice_play_dbg_t d;

    d.state = (uint8_t)state;
    d.gated = gated ? 1u : 0u;
    d.enabled = enabled ? 1u : 0u;
    d.wanted = wanted ? 1u : 0u;
    d.call_on = call_on ? 1u : 0u;
    d.queued = pcm_in - pcm_out;
    return d;
}

/* ---- the beeps (sound.c) ---- */

void voice_play_beep_begin(void)
{
    task_start();
    beep_on = true;
}

bool voice_play_beep_ready(void)
{
    return beep_on && (state == PLAY);
}

bool voice_play_beep_put(const int16_t x[16])
{
    if (((beep_in - beep_out) >= BEEP_BLOCKS) || (state != PLAY)) {
        return false;
    }
    memcpy(beep[beep_in % BEEP_BLOCKS], x, sizeof(beep[0]));
    beep_in++;
    return true;
}

void voice_play_beep_end(void)
{
    beep_on = false;
}

bool voice_play_beep_busy(void)
{
    return beep_on || (beep_in != beep_out) || ((xTaskGetTickCount() - beep_last) < pdMS_TO_TICKS(FIFO_MS));
}
