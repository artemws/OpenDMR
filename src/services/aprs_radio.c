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
 * OpenDMR, service: the APRS receiver (#366), aprs_radio.h. The recording comes from afrx.c a few samples
 * every 1 ms (8 kHz), aprs_demod.c finds the frames in it; the prototype keeps them for tools over the cable.
 *
 * The speaker's FM on these channels played from the same samples (aprs_radio_denoise), its noise reduced: the
 * CPU's whine (lines every 10, 25 and 32 ms, the GPS module's 1250 Hz) and the hiss under it. Frames of 8 ms every
 * 4 ms (sqrt Hann windows), 33 bands of 125 Hz; each band's noise the least of its smoothed power (rising ~2 dB a
 * second, so a changed noise is followed; ~33 dB the first 0.6 s after a start); its gain Wiener's from the decision
 * directed SNR estimate (Ephraim and Malah: the gain moves smoothly, little musical noise), at least nr_floor. A band
 * the voice fills keeps its sound, a band of noise only is turned down; no gate (one gain for the whole sound was heard
 * going up and down). Tried offline
 * first on a recording of a quiet carrier with a voice added (2026-12-13): the pauses' 300 - 3400 Hz -68.6 to -78 dBFS,
 * the voice's level the same (frames of 16 ms: heard no better, 4 ms more delay). The sound 4 ms (a hop) after the
 * recording, the queue after it ~4 ms (trim_queue()). The playback as SSB's (4 ms frames), its amplifier the
 * squelch's (voice_play squelch_amp). On the radio (COM22, a quiet carrier): 300 - 3400 Hz -68.5 to -83 dBFS.
 */

#include <string.h>

#include "FreeRTOS.h"
#include "task.h"
#include "afrx.h"
#include "systime.h"
#include "aprs_radio.h"
#include "sstv_rx.h"
#include "p25_phy.h"
#include "vocoder.h"
#include "voice_play.h"
#include "extra_options.h"
#include "tone_control.h"

#define OVERLAY_BSS __attribute__((section(".aprs_bss"))) // the overlay RAM (ckcpu.ld .aprs_rx), not zeroed

int16_t aprs_radio_tap[APRS_RADIO_TAP] OVERLAY_BSS;
volatile uint32_t aprs_radio_tap_n;
volatile uint32_t aprs_radio_tap_arm;
volatile aprs_radio_stats_t aprs_radio_stats;
uint8_t aprs_radio_heard[APRS_RADIO_HEARD][APRS_DEMOD_FRAME_MAX] OVERLAY_BSS;
volatile uint16_t aprs_radio_heard_len[APRS_RADIO_HEARD];
volatile uint32_t aprs_radio_heard_n;

static aprs_demod demod OVERLAY_BSS;

#define FRAME      32 // samples a playback frame: 4 ms
#define PCM_FRAMES 40
#define NR_N       64 // the noise reduction's frames: 8 ms ...
#define NR_HOP     32 // ... one every 4 ms (each sample in two)
#define NR_BINS    (NR_N / 2 + 1)
#define SNR_MAX    65535u // Q8: 24 dB
#define DD_KEEP    251    // the decision directed estimate: 0.98 of the last frame's (Q8)
#define DD_NEW     5      // 0.02 of this one's
// After a start the noise followed up fast for a while: its first frames' least, often under the noise (the path
// still settling), left a band's noise taken for sound, a noise loud and "running water" for seconds (#394)
#define NR_FAST_FRAMES 150 // 0.6 s
#define NR_FAST_RISE   5   // 1/2^5 a frame: ~33 dB a second
// The first frames after a start are near silence (the path settling): a noise taken from them was ~65 dB low, the
// fast rise took back only 20 dB of it, and the noise went through unreduced for ~11 s, then 15 dB quieter at once
// (#394, measured 2026-12-17). Each band's noise is its smoothed power once the path has settled, then followed
#define NR_SETTLE_FRAMES 25 // 100 ms

volatile uint8_t aprs_radio_denoise = 1;      // 0: never through the CPU (tests; the option is Sound options')
volatile uint16_t aprs_radio_nr_floor = 5827; // the least gain of a band, Q15: -15 dB (32767: no reduction)
volatile uint8_t aprs_radio_nr_rise = 9;      // the noise followed up 1/2^rise a frame: ~2 dB a second
volatile uint16_t aprs_radio_queue_max = 160; // samples: 20 ms at most
volatile uint16_t aprs_radio_queue_spare = 0;  // samples the queue keeps at its lowest (trim_queue()): ~4.6 ms on
                                              // average, no underruns (measured 2026-12-13)
volatile uint8_t aprs_radio_tap_out;          // 1: the tap records what is played, not the recording
volatile uint32_t aprs_radio_play_debug[4];   // frames reduced, the longest one (us), band 8's gain (1 kHz), frames dropped
volatile uint32_t aprs_radio_play_stats[2];   // the playback's underruns, blocks written
volatile uint32_t aprs_radio_play_us;         // the frames' time, all (us)

// sqrt Hann (periodic, Q15): as analysis and synthesis window a Hann, whose frames NR_HOP apart add up to one; the
// FFT's twiddles e^(-j 2 pi k / NR_N), Q15
static const int16_t WINDOW[NR_N] = {
    0, 1608, 3212, 4808, 6393, 7962, 9512, 11039, 12539, 14010, 15446, 16846,
    18204, 19519, 20787, 22005, 23170, 24279, 25329, 26319, 27245, 28105, 28898, 29621,
    30273, 30852, 31356, 31785, 32137, 32412, 32609, 32728, 32767, 32728, 32609, 32412,
    32137, 31785, 31356, 30852, 30273, 29621, 28898, 28105, 27245, 26319, 25329, 24279,
    23170, 22005, 20787, 19519, 18204, 16846, 15446, 14010, 12539, 11039, 9512, 7962,
    6393, 4808, 3212, 1608};
static const int16_t TW_COS[NR_N / 2] = {
    32767, 32609, 32137, 31356, 30273, 28898, 27245, 25329, 23170, 20787, 18204, 15446,
    12539, 9512, 6393, 3212, 0, -3212, -6393, -9512, -12539, -15446, -18204, -20787,
    -23170, -25329, -27245, -28898, -30273, -31356, -32137, -32609};
static const int16_t TW_SIN[NR_N / 2] = {
    0, -3212, -6393, -9512, -12539, -15446, -18204, -20787, -23170, -25329, -27245, -28898,
    -30273, -31356, -32137, -32609, -32767, -32609, -32137, -31356, -30273, -28898, -27245, -25329,
    -23170, -20787, -18204, -15446, -12539, -9512, -6393, -3212};

static int16_t pcm[PCM_FRAMES * FRAME] OVERLAY_BSS;
static volatile bool decode; // the APRS frames looked for (an APRS channel, asked), not only FM played (#580)
static bool nr_on;           // the played FM's noise reduced (the option, at the start)

static struct {
    int16_t in[NR_N];         // the last frame's second half, then the next hop's samples
    uint16_t fill;            // samples of the next hop so far
    int32_t re[NR_N], im[NR_N];
    int32_t ola[NR_HOP];      // the last frame's second half, windowed: added to the next one's first
    int64_t smooth[NR_BINS];  // each band's power, smoothed
    int64_t noise[NR_BINS];   // each band's noise: the smoothed power's least, rising slowly
    uint16_t gain[NR_BINS];   // the last frame's gains, Q15
    uint16_t snr[NR_BINS];    // the last frame's power over the noise, Q8
    bool started;
    uint16_t frames;          // since the start, up to NR_FAST_FRAMES
    int16_t *frame;
    uint16_t fill_out;
    uint16_t low;             // the queue's least before a frame, this window
    uint8_t puts;             // frames put this window
    uint8_t trim;             // frames still to drop
} pl OVERLAY_BSS;
static volatile bool playing; // the samples played (aprs_radio_play())

static const voice_play_cfg_t play_cfg = {
    .frames = pcm,
    .count = PCM_FRAMES,
    .frame_samples = FRAME,
    .start = 1,
    .underruns = &aprs_radio_play_stats[0],
    .writes = &aprs_radio_play_stats[1],
    .squelch_amp = true,
};

// The FFT in place (radix 2, the bit reversed order first), in block floating point: all in 32 bits (64 bit
// products took a frame 3.2 ms). Before each stage the values under 2^14 (halved together as
// needed): a butterfly then stays under 2^15.3, its products under 2^30. Returns the halvings: the result is the
// transform over 2^returned
#define FFT_LIMIT (1 << 14)
static int fft(int32_t *re, int32_t *im)
{
    int shifts = 0;
    for (unsigned i = 1, j = 0; i < NR_N; i++) {
        unsigned bit = NR_N >> 1;
        for (; j & bit; bit >>= 1) {
            j ^= bit;
        }
        j ^= bit;
        if (i < j) {
            int32_t t = re[i];
            re[i] = re[j];
            re[j] = t;
            t = im[i];
            im[i] = im[j];
            im[j] = t;
        }
    }
    for (unsigned len = 2; len <= NR_N; len <<= 1) {
        int32_t top = 0;
        for (unsigned i = 0; i < NR_N; i++) {
            int32_t m = re[i] < 0 ? -re[i] : re[i];
            int32_t n = im[i] < 0 ? -im[i] : im[i];
            top |= m | n;
        }
        int down = 0;
        while ((top >> down) >= FFT_LIMIT) {
            down++;
        }
        if (down) {
            for (unsigned i = 0; i < NR_N; i++) {
                re[i] >>= down;
                im[i] >>= down;
            }
            shifts += down;
        }
        unsigned half = len >> 1;
        unsigned step = NR_N / len;
        for (unsigned i = 0; i < NR_N; i += len) {
            for (unsigned k = 0; k < half; k++) {
                int32_t c = TW_COS[k * step];
                int32_t s = TW_SIN[k * step];
                unsigned a = i + k;
                unsigned b = a + half;
                int32_t tr = ((re[b] * c) - (im[b] * s)) >> 15;
                int32_t ti = ((re[b] * s) + (im[b] * c)) >> 15;
                re[b] = re[a] - tr;
                im[b] = im[a] - ti;
                re[a] += tr;
                im[a] += ti;
            }
        }
    }
    return shifts;
}

// p / n, Q8, at most SNR_MAX
static uint32_t ratio_q8(uint64_t p, uint64_t n)
{
    if (n >> 23) {
        int down = 41 - __builtin_clzll(n); // n under 2^23 after
        n >>= down;
        p >>= down;
    }
    if (n == 0) {
        n = 1;
    }
    if (p > (n * 255u)) {
        return SNR_MAX;
    }
    return (uint32_t)(((uint32_t)p << 8) / (uint32_t)n);
}

// A band's gain from its power (Wiener, the decision directed SNR estimate: smooth, little musical noise)
static uint16_t band_gain(int k, int64_t power)
{
    int64_t *sm = &pl.smooth[k];
    int64_t *no = &pl.noise[k];
    if (!pl.started) {
        *sm = power;
        *no = power;
        pl.gain[k] = 32767;
        pl.snr[k] = 256;
    }
    *sm += (power - *sm) >> 2;
    if (pl.frames == NR_SETTLE_FRAMES) {
        *no = *sm;
    } else if (*sm < *no) {
        *no = *sm;
    } else {
        *no += (*no >> ((pl.frames < NR_FAST_FRAMES) ? NR_FAST_RISE : aprs_radio_nr_rise)) + 1;
    }
    uint32_t snr = ratio_q8((uint64_t)power, (uint64_t)(*no + (*no >> 1))); // the noise's least biased up: x1.5
    uint32_t g2 = ((uint32_t)pl.gain[k] * pl.gain[k]) >> 15;
    uint32_t xi = ((DD_KEEP * ((g2 * pl.snr[k]) >> 15)) >> 8) + (((snr > 256u) ? (snr - 256u) : 0u) * DD_NEW >> 8);
    uint32_t g = (xi << 15) / (xi + 256u);
    g = (g > 32767u) ? 32767u : g;
    g = (g < aprs_radio_nr_floor) ? aprs_radio_nr_floor : g;
    pl.gain[k] = (uint16_t)g;
    pl.snr[k] = (uint16_t)snr;
    return (uint16_t)g;
}

static void play_init(void)
{
    memset(&pl, 0, sizeof(pl));
}

// The delay: the queue as short as it can be. The playback takes the samples at the rate they come (the modem's clock
// both), so what queued while the speaker started (PATH_SETTLE_MS + AMP_START_MS) would stay for good; the frames come
// NR_HOP at once, so it swings by that much. Every TRIM_WINDOW frames its least before a frame: what is over
// queue_spare is dropped, a frame at a time (a few at the start, then none: measured 2026-12-13). True: drop this one
#define TRIM_WINDOW 64 // frames: 256 ms
static bool trim_queue(uint32_t queued)
{
    if (queued >= aprs_radio_queue_max) {
        return true;
    }
    if (pl.puts == 0 || queued < pl.low) {
        pl.low = (uint16_t)queued;
    }
    if (++pl.puts >= TRIM_WINDOW) {
        pl.puts = 0;
        if (pl.low >= (uint32_t)aprs_radio_queue_spare + FRAME) {
            pl.trim = (uint8_t)((pl.low - aprs_radio_queue_spare) / FRAME);
        }
    }
    if (pl.trim) {
        pl.trim--;
        return true;
    }
    return false;
}

static void play_sample(int32_t out)
{
    out = (out > 32767) ? 32767 : ((out < -32768) ? -32768 : out);
    if (aprs_radio_tap_out && (aprs_radio_tap_arm == 2) && (aprs_radio_tap_n < APRS_RADIO_TAP)) {
        aprs_radio_tap[aprs_radio_tap_n++] = (int16_t)out;
        if (aprs_radio_tap_n >= APRS_RADIO_TAP) {
            aprs_radio_tap_arm = 0;
        }
    }
    if (!pl.frame) {
        pl.frame = voice_play_frame(); // NULL: the queue full (or not playing), the sample dropped
        pl.fill_out = 0;
    }
    if (pl.frame) {
        pl.frame[pl.fill_out++] = (int16_t)out;
        if (pl.fill_out == FRAME) {
            if (!trim_queue(voice_play_queued_samples())) {
                voice_play_put();
            } else {
                aprs_radio_play_debug[3]++;
            }
            pl.frame = 0;
        }
    }
}

// x times 2^e (e < 0: rounded)
static int32_t scale(int32_t x, int e)
{
    if (e >= 0) {
        return x << e;
    }
    return (x + (1 << (-e - 1))) >> -e;
}

// A frame (the last NR_N samples): the bands' gains, back to samples, NR_HOP of them played. The frame first made as
// loud as the FFT takes (up: its quiet noise keeps its precision), the powers then put back to one scale (Q16)
static void reduce(void)
{
    uint32_t t0 = systime_get_us();
    int32_t top = 0;
    for (int n = 0; n < NR_N; n++) {
        pl.re[n] = ((int32_t)pl.in[n] * WINDOW[n]) >> 15;
        pl.im[n] = 0;
        top |= (pl.re[n] < 0) ? -pl.re[n] : pl.re[n];
    }
    int up = 0;
    while (top && ((top << (up + 1)) < FFT_LIMIT)) {
        up++;
    }
    for (int n = 0; n < NR_N; n++) {
        pl.re[n] <<= up;
    }
    int ex = fft(pl.re, pl.im) - up; // the spectrum: what is in re / im times 2^ex
    int pe = 2 * ex + 16;            // the power's, to Q16
    for (int k = 0; k < NR_BINS; k++) {
        uint32_t ar = (uint32_t)((pl.re[k] < 0) ? -pl.re[k] : pl.re[k]);
        uint32_t ai = (uint32_t)((pl.im[k] < 0) ? -pl.im[k] : pl.im[k]);
        uint32_t p32 = (ar * ar) + (ai * ai); // each under 2^15.3: under 2^31.6
        int64_t power = (pe >= 0) ? ((int64_t)p32 << pe) : (int64_t)(p32 >> ((-pe < 63) ? -pe : 63));
        int32_t g = band_gain(k, power);
        pl.re[k] = (pl.re[k] * g) >> 15;
        pl.im[k] = -((pl.im[k] * g) >> 15); // conjugated: the inverse through the forward FFT
        if ((k > 0) && (k < (NR_N / 2))) {
            pl.re[NR_N - k] = pl.re[k]; // a real signal's spectrum: X[N - k] = conj(X[k]), conjugated again
            pl.im[NR_N - k] = -pl.im[k];
        }
    }
    pl.started = true;
    if (pl.frames < NR_FAST_FRAMES) {
        pl.frames++;
    }
    int oe = ex + fft(pl.re, pl.im) - 6; // the real part: NR_N (2^6) times the frame, times 2^-oe
    for (int n = 0; n < NR_HOP; n++) {
        play_sample(pl.ola[n] + scale((pl.re[n] * WINDOW[n]) >> 15, oe));
        pl.ola[n] = scale((pl.re[n + NR_HOP] * WINDOW[n + NR_HOP]) >> 15, oe);
    }
    memmove(pl.in, &pl.in[NR_HOP], NR_HOP * sizeof(pl.in[0]));
    aprs_radio_play_debug[0]++;
    uint32_t took = systime_get_us() - t0;
    aprs_radio_play_us += took;
    if (took > aprs_radio_play_debug[1]) {
        aprs_radio_play_debug[1] = took;
    }
    aprs_radio_play_debug[2] = pl.gain[8];
}

static void play(const int16_t *x, int n)
{
    if (!nr_on) { // played for the bass and treble only (voice_play.c applies them): as recorded
        for (int i = 0; i < n; i++) {
            play_sample(x[i]);
        }
        return;
    }
    for (int i = 0; i < n; i++) {
        pl.in[NR_HOP + pl.fill++] = x[i];
        if (pl.fill == NR_HOP) {
            pl.fill = 0;
            reduce();
        }
    }
}
static void heard(void *ctx, const uint8_t *frame, int length)
{
    uint32_t k = aprs_radio_heard_n % APRS_RADIO_HEARD;

    (void)ctx;
    memcpy(aprs_radio_heard[k], frame, (size_t)length);
    aprs_radio_heard_len[k] = (uint16_t)length;
    aprs_radio_heard_n++;
}

static void rx_init(void)
{
    aprs_demod_init(&demod, heard, NULL);
    aprs_radio_heard_n = 0;
    play_init();
    sstv_rx_start();
}

static void samples(int16_t *x, int n)
{
    if (decode) {
        aprs_demod_samples(&demod, x, n);
        aprs_radio_stats.crc_errors = demod.crc_errors;
    }
    sstv_rx_samples(x, n);
    if (aprs_radio_tap_arm == 1) { // armed: from these samples on
        aprs_radio_tap_n = 0;
        aprs_radio_tap_arm = 2;
    }
    if (playing) {
        play(x, n);
    }
    if ((aprs_radio_tap_arm != 2) || aprs_radio_tap_out) {
        return;
    }
    uint32_t room = APRS_RADIO_TAP - aprs_radio_tap_n;
    uint32_t take = ((uint32_t)n < room) ? (uint32_t)n : room;

    memcpy(&aprs_radio_tap[aprs_radio_tap_n], x, take * sizeof(x[0]));
    aprs_radio_tap_n += take;
    if (aprs_radio_tap_n >= APRS_RADIO_TAP) {
        aprs_radio_tap_arm = 0;
    }
}

// the recording's samples until the task reads them (p25_phy.c afrec_ring(): the 1 ms tick writes)
#define REC_RING 1024
static int16_t rec_ring[REC_RING] OVERLAY_BSS;

static const afrx_ops_t ops = {
    .bw = AFREC_BW_FLAT,
    .overlay = OVERLAY_APRS,
    .rate = AFREC_8K, // the recording resampled to 8 kHz (p25_phy.c)
    .ring = rec_ring,
    .ring_n = REC_RING,
    .rx_init = rx_init,
    .samples = samples,
    .end_call = sstv_rx_stop, // the task done with the overlay: the images' rest into the flash before it is another's
    .stats = {
        .halves = &aprs_radio_stats.halves,
        .missed = &aprs_radio_stats.missed_halves,
        .busy_us_max = &aprs_radio_stats.busy_max_us,
    },
};

static bool play_on; // the speaker's FM played from here while running (aprs_radio_start(), aprs_radio_play())

// The speaker's FM played from here: its noise reduced (the option), or the bass and treble set (#580)
static bool play_wanted(void)
{
    return aprs_radio_denoise_wanted() || tone_control_on();
}

bool aprs_radio_start(bool speaker, bool frames)
{
    aprs_radio_tap_arm = 0;
    decode = frames;
    nr_on = aprs_radio_denoise_wanted();
    play_on = play_wanted();
    if (!afrx_start(&ops)) {
        return false;
    }
    aprs_radio_play(speaker);
    return true;
}

#define PLAY_OFF_MS 100 // the playback's path back (voice_play.c: the amplifier's 20 ms, a beep's end): at most

void aprs_radio_play(bool on)
{
    if (!play_on || !afrx_running(&ops) || (on == playing)) {
        return;
    }
    if (on) {
        voice_play_start(&play_cfg);
        playing = true;
        return;
    }
    playing = false;
    voice_play_stop();
    for (int ms = 0; (ms < PLAY_OFF_MS) && !voice_play_idle(); ms++) {
        vTaskDelay(pdMS_TO_TICKS(1));
    }
}

bool aprs_radio_denoise_wanted(void)
{
    return (aprs_radio_denoise != 0) && !extra_option(EXTRA_OPTION_APRS_DENOISE_OFF);
}

void aprs_radio_decode(bool frames)
{
    decode = frames;
}

bool aprs_radio_denoise_changed(void)
{
    return afrx_running(&ops) && ((play_on != play_wanted()) || (nr_on != aprs_radio_denoise_wanted()));
}

bool aprs_radio_playing(void)
{
    return playing;
}

void aprs_radio_stop(void)
{
    if (afrx_running(&ops)) {
        aprs_radio_play(false);
        afrx_stop();
    }
}
