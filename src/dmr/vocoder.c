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

// Our own AMBE+2 vocoder (vocoder/c/ambe, built from there by the Makefile): its code, hot tables and variables run
// from the RAM at 0x44400 (ckcpu.ld .vocoder_overlay), read from the firmware data (services/fwdata.h) at the HR_C7000
// task's first codec call (vocoder_sync()). The stock codec is not supported.
#include <string.h>

#include "FreeRTOS.h"
#include "task.h"
#include "hw.h"
#include "vocoder.h"
#include "ambe.h"
#include "imbe.h"
#include "rx_capture.h"
#include "systime.h"
#include "p25_radio.h"
#include "fwdata.h"

extern uint8_t __vocoder_ram_start[], __vocoder_load_end[], __vocoder_ram_end[], __vocoder_flash_start[];
extern uint8_t __p25_ram_start[], __p25_load_end[], __p25_ram_end[], __p25_flash_start[];
extern uint8_t __p25_codec_bss_end[];
extern uint8_t __m17_ram_start[], __m17_load_end[], __m17_ram_end[], __m17_flash_start[];

#define RTS 0x783C // CK803 "rts"

// An overlay into its RAM: the code and tables from the firmware data in the data flash (flash: its raw address), the
// variables cleared (ckcpu.ld: not in the image). Without the firmware data (fwdata.h) the RAM is filled with "rts":
// a call into the codec returns at once instead of running garbage (no voice; radio_tx.c refuses the digital modes'
// transmit)
static void overlay_load(uint8_t *ram, uint8_t *load_end, uint8_t *ram_end, const uint8_t *flash)
{
    if (!fwdata_read((uint32_t)flash, ram, (uint32_t)(load_end - ram))) {
        for (uint16_t *p = (uint16_t *)ram; p < (uint16_t *)load_end; p++) {
            *p = RTS;
        }
    }
    memset(load_end, 0, (size_t)(ram_end - load_end));
}

static uint8_t overlay = OVERLAY_NONE; // which one is in the overlay RAM (ckcpu.ld)
static volatile uint8_t owner = OVERLAY_NONE; // overlay_claim()
volatile uint32_t overlay_refused;
#define loaded (overlay == OVERLAY_AMBE) // the vocoder is in the RAM

// The encoder's profile (vocoder/c/ambe/ambe_enc.c PROF): APB clocks (84 MHz) a step, summed; read over the cable
uint32_t ambe_prof[AMBE_PROF_N];

uint32_t ambe_now(void)
{
    TickType_t t;
    uint32_t c;
    do {
        t = xTaskGetTickCount();
        c = TIMER_CURRENT(0); // counts down from TIMER_LOADCOUNT(0) a tick
    } while (t != xTaskGetTickCount());
    return t * TIMER_LOADCOUNT(0) + (TIMER_LOADCOUNT(0) - c);
}

// Our decoder's and encoder's state: in the overlay, zeroed by every load
static ambe_decoder decoder __attribute__((section(".vocoder_bss")));
static ambe_encoder encoder __attribute__((section(".vocoder_bss")));
static uint8_t decoder_ready __attribute__((section(".vocoder_bss")));
static uint8_t encoder_ready __attribute__((section(".vocoder_bss")));

// The P25 encoder for the tests over the cable (imbe_enc_test, vocoder_bench 5): in the P25 overlay
static imbe_encoder imbe_encoder_test __attribute__((section(".p25_bss")));
uint8_t imbe_enc_ready __attribute__((section(".p25_bss"))); // 0: the next frame starts a fresh encoder

// one frame of 160 samples -> u88 (88 parameter bits); 1 a frame out, 0 not yet (the encoder's delay), 0xFFFFFFFF
// without the P25 overlay (the radio on a P25 channel)
uint32_t imbe_enc_test(const int16_t *pcm, uint8_t *u88)
{
    if (overlay != OVERLAY_P25) {
        return 0xFFFFFFFF;
    }
    if (!imbe_enc_ready) {
        imbe_enc_init(&imbe_encoder_test);
        imbe_enc_ready = 1;
    }
    return (uint32_t)imbe_enc_frame(&imbe_encoder_test, pcm, u88);
}

void vocoder_load(void)
{
    overlay_load(__vocoder_ram_start, __vocoder_load_end, __vocoder_ram_end, __vocoder_flash_start);
    overlay = OVERLAY_AMBE;
}

bool vocoder_sync(void)
{
    if (!loaded) {
        if ((owner != OVERLAY_NONE) && (owner != OVERLAY_AMBE)) {
            overlay_refused++;
            return false;
        }
        vocoder_load();
    }
    return true;
}

void overlay_use(int which)
{
    if (overlay == which) {
        return;
    }
    if ((owner != OVERLAY_NONE) && (owner != which)) {
        overlay_refused++;
        return;
    }
    if (which == OVERLAY_P25) {
        overlay_load(__p25_ram_start, __p25_load_end, __p25_ram_end, __p25_flash_start);
        overlay = OVERLAY_P25;
    } else if (which == OVERLAY_M17) {
        overlay_load(__m17_ram_start, __m17_load_end, __m17_ram_end, __m17_flash_start);
        overlay = OVERLAY_M17;
    } else if (which == OVERLAY_AMBE) {
        vocoder_load();
    } else if (which == OVERLAY_APRS) {
        overlay = OVERLAY_APRS; // nothing to load: the RAM is the APRS receiver's (its state set up by itself)
    } else if (which == OVERLAY_IDENT) {
        overlay = OVERLAY_IDENT; // the same: the mode identification receiver's
    } else if (which == OVERLAY_SSTV_TX) {
        overlay = OVERLAY_SSTV_TX; // the same: the SSTV sender's
    } else if (which == OVERLAY_TETRA) {
        overlay = OVERLAY_TETRA; // the same: the TETRA receiver's
    } else if (which == OVERLAY_YSF_VW) {
        overlay_load(__p25_ram_start, __p25_load_end, __p25_codec_bss_end, __p25_flash_start);
        overlay = OVERLAY_YSF_VW;
    }
}

int overlay_loaded(void)
{
    return overlay;
}


void overlay_claim(int which)
{
    owner = OVERLAY_NONE; // (released, or the owner switching: YSF's DN / VW)
    overlay_use(which);
    owner = (uint8_t)which;
}

void overlay_release(void)
{
    owner = OVERLAY_NONE;
}

bool vocoderMapFrameBits(uint8_t *frame9, void (*fn)(void *ctx, uint8_t d49[49]), void *ctx)
{
    uint8_t d49[49];

    if (!vocoder_sync()) {
        return false;
    }
    ambe_decode_frame(frame9, d49);
    fn(ctx, d49);
    ambe_encode_frame(d49, frame9);
    return true;
}

void vocoderDecodeFrame(const uint8_t *in9, int16_t *pcm)
{
    if (!decoder_ready) {
        ambe_dec_init(&decoder);
        decoder_ready = 1;
    }
    rx_capture_frame(in9, ambe_dec_frame(&decoder, in9, pcm)); // debug: the frames to the flash (rx_capture.h)
}

void vocoderDecodeFrameDstar(const uint8_t *in9, int16_t *pcm)
{
    if (!decoder_ready) {
        ambe_dec_init(&decoder);
        decoder_ready = 1;
    }
    (void)ambe_dec_frame_dstar(&decoder, in9, pcm);
}

// Over the cable (tests of the receive against known content: dmr_soft/py): not 0, every frame sent is the 1031 Hz
// tone frame of the hotspot's DMR test file instead of the mic's (DMR and NXDN transmit)
volatile uint32_t vocoder_tx_test;
static uint32_t enc_logged; // frames of this transmission in the delay log (p25_radio.c)

void vocoderEncodeFrame(const int16_t *pcm, uint8_t *out9)
{
    if (vocoder_tx_test) {
        static const uint8_t tone[9] = {0xCE, 0xA8, 0xFE, 0x83, 0xAC, 0xC4, 0x58, 0x20, 0x0A};
        memcpy(out9, tone, 9);
        return;
    }
    if (!encoder_ready || encoder.dstar) {
        ambe_enc_init(&encoder);
        encoder_ready = 1;
        enc_logged = 0;
    }
    uint32_t t0 = systime_get_us();
    if (!ambe_enc_frame(&encoder, pcm, out9)) {
        // The encoder's first frame (it looks a frame ahead) writes nothing: the callers send out9 as it is, which
        // was a frame of the last transmission (#597). AMBE+2 silence instead
        static const uint8_t silence[9] = {0xB9, 0xE8, 0x81, 0x52, 0x61, 0x73, 0x00, 0x2A, 0x6B};
        memcpy(out9, silence, 9);
    }
    if (enc_logged < 12) {
        enc_logged++;
        p25_ev_log(39, (uint16_t)((systime_get_us() - t0) / 100)); // the delay log: a frame encoded (0.1 ms)
    }
}

bool vocoderEncodeFrameDstar(const int16_t *pcm, uint8_t *out9)
{
    if (!encoder_ready || !encoder.dstar) {
        ambe_enc_init_dstar(&encoder);
        encoder_ready = 1;
    }
    return ambe_enc_frame(&encoder, pcm, out9) != 0;
}

void vocoderReset(void)
{
    if (loaded) { // else its variables are not there yet: the load starts it afresh
        decoder_ready = 0;
        encoder_ready = 0;
    }
    rx_capture_new_call();
}

uint32_t vocoder_bench(uint32_t what_n, const uint8_t *data)
{
    uint32_t what = what_n >> 16, n = what_n & 0xFFFF;
    TickType_t t0 = xTaskGetTickCount();
    if (what == 0 || what == 1) {
        volatile float a = 1.0001f, b = 0.9999f;
        float acc = 1.0f;
        for (uint32_t i = 0; i < n; i++) {
            for (int k = 0; k < 1000; k++) {
                acc = what == 0 ? acc * a : acc + b;
            }
        }
        a = acc;
    } else if (what == 2) {
        volatile int32_t a = 3, b = 5;
        int32_t acc = 0, x = a, y = b;
        for (uint32_t i = 0; i < n; i++) {
            for (int k = 0; k < 1000; k++) {
                acc += x * y;
                x += 1;
            }
        }
        a = acc;
    } else if ((what == 3 || what == 4) && loaded) { // our code is in the RAM (after the first DMR call)
        static int16_t pcm[AMBE_N];
        uint8_t out[9];
        for (uint32_t i = 0; i < n; i++) {
            if (what == 3) {
                vocoderDecodeFrame(data + 9 * i, pcm);
            } else { // data: 4 frames of PCM, used over and over
                vocoderEncodeFrame((const int16_t *)data + AMBE_N * (i % 4), out);
            }
        }
    } else if (what == 5 && overlay == OVERLAY_P25) { // the P25 encoder; data: 4 frames of PCM
        uint8_t u[88];
        for (uint32_t i = 0; i < n; i++) {
            imbe_enc_test((const int16_t *)data + IMBE_N * (i % 4), u);
        }
    } else {
        return 0xFFFFFFFF;
    }
    return (uint32_t)(xTaskGetTickCount() - t0) * portTICK_PERIOD_MS;
}

