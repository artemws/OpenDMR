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

// Our own AMBE+2 vocoder (vocoder/c/ambe), run from the RAM (ckcpu.ld .vocoder_overlay)
#ifndef VOCODER_H
#define VOCODER_H

#include <stdbool.h>
#include <stdint.h>

// Copies the vocoder into its RAM if it isn't there yet; the HR_C7000 task only. false: the RAM is another overlay's
// owner's (overlay_claim()): the vocoder not there, the caller does without it
bool vocoder_sync(void);

// The overlay RAM (ckcpu.ld): our AMBE vocoder (DMR) or the P25 receiver's IMBE decoder, one at a time. Loads the one
// asked for (zeroing its variables) if the other one is there.
// OVERLAY_APRS: no code, only the RAM (ckcpu.ld .aprs_rx) for the APRS receiver (aprs_radio.c)
// OVERLAY_YSF_VW: the P25 overlay's IMBE code for YSF VW calls, only the codec's variables cleared: the YSF receiver's
// state (ckcpu.ld .ysf_rx, above them) kept
// OVERLAY_IDENT: no code, only the RAM (ckcpu.ld .ident_rx) for the mode identification receiver (ident_radio.c)
// OVERLAY_SSTV_TX: no code, only the RAM (ckcpu.ld .sstv_tx) for the SSTV sender (sstv_tx.c)
// OVERLAY_TETRA: no code, only the RAM (ckcpu.ld .tetra_rx) for the TETRA receiver (tetra_radio.c)
enum { OVERLAY_NONE, OVERLAY_AMBE, OVERLAY_P25, OVERLAY_M17, OVERLAY_APRS, OVERLAY_YSF_VW, OVERLAY_IDENT,
       OVERLAY_SSTV_TX, OVERLAY_TETRA };
void overlay_use(int which);
int overlay_loaded(void); // which one is in the RAM
// The owner of the overlay RAM while a receiver or transmitter runs from it (P25, NXDN, M17: their code, state and
// task stacks): until it releases it, no other overlay is loaded over it. The DMR engine may still call codecInit()
// when it doesn't stand aside (p25_phy_active() false: the moments around a transmission's start and end); loading the
// vocoder then pulled the RAM from under the running task. Refused loads are counted (overlay_refused, over the cable).
// The owner may claim another one while it runs (YSF: AMBE for DN, OVERLAY_YSF_VW for VW); afrx.c, the only owner,
// releases whichever it holds.
void overlay_claim(int which);
void overlay_release(void);
extern volatile uint32_t overlay_refused;
// Copies it into the RAM again (after a test overwrote it: vocoder/py/ram_test.py); its state starts afresh
void vocoder_load(void);

// One 9-byte AMBE frame as on air through `fn` on its 49 vocoder bits (one a byte), in place: the FEC taken off, `fn`
// (DMR Enhanced Privacy's XOR, dmr_ep_glue.c), the FEC put back. false: the vocoder not loaded (another overlay's
// owner), the frame untouched
bool vocoderMapFrameBits(uint8_t *frame9, void (*fn)(void *ctx, uint8_t d49[49]), void *ctx);

// One 9-byte AMBE frame -> 160 samples / 160 samples -> one frame (one frame of delay), the vocoder loaded
void vocoderDecodeFrame(const uint8_t *in9, int16_t *pcm);
// D-STAR's AMBE 3600x2400: a voice frame's 9 bytes as on air -> 160 samples (the same decoder's state)
void vocoderDecodeFrameDstar(const uint8_t *in9, int16_t *pcm);
void vocoderEncodeFrame(const int16_t *pcm, uint8_t *out9);
// D-STAR's AMBE 3600x2400, the frame as sent; false: none yet (the encoder's frame of delay)
bool vocoderEncodeFrameDstar(const int16_t *pcm, uint8_t *out9);
// A new call: our encoder and decoder start afresh at their next frame (codecInit())
void vocoderReset(void);

// Timing over the cable (vocoder/py/vocoder_bench.py, called through the stack trampoline): what_n = what << 16 | n,
// returns the milliseconds for n runs of
//   0: 1000 float multiplies, 1: 1000 float adds, 2: 1000 integer multiply-adds,
//   3: our decoder on a frame of data (n frames, data: n x 9 bytes)
//   4: our encoder on n frames (data: 4 frames of 160 samples, used over and over)
// 3 and 4 need the vocoder loaded, after the first DMR call (0xFFFFFFFF if not).
uint32_t vocoder_bench(uint32_t what_n, const uint8_t *data);

#endif
