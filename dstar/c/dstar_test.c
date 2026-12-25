/*
 * The firmware's D-STAR receiver code on the PC (src/services/dstar_demod.c, dstar_core.c, the vocoder):
 *
 *   dstar_test rx in.raw [out.raw] [bits.txt]
 *
 * in.raw: the radio's discriminator recording (19.2 kHz, int16). Prints the headers, the frames (each superframe's
 * first), the slow data message and the counters; out.raw: the voice decoded (8 kHz PCM); bits.txt: the demodulated
 * bits, one a line (to compare with dstar/py/gmsk8k.py).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ambe.h"
#include "dstar_core.h"
#include "dstar_demod.h"

static dstar_rx rx;
static ambe_decoder dec;
static FILE *pcm_out, *bits_out;
static long voice_frames;
// the call as dstar_radio.c follows it (its rules copied: keep them the same)
static int call_active, header_seen;
static long played, calls;

static void print_header(const char *what)
{
    char rpt2[9], rpt1[9], ur[9], my1[9], my2[5];
    dstar_field(&rx.header[DSTAR_H_RPT2], 8, rpt2);
    dstar_field(&rx.header[DSTAR_H_RPT1], 8, rpt1);
    dstar_field(&rx.header[DSTAR_H_YOUR], 8, ur);
    dstar_field(&rx.header[DSTAR_H_MY1], 8, my1);
    dstar_field(&rx.header[DSTAR_H_MY2], 4, my2);
    printf("%s: %s, metric %d, flags %02X %02X %02X, MY %s/%s UR %s RPT1 %s RPT2 %s\n", what,
           rx.header_ok ? "ok" : "P_FCS BAD", rx.header_metric, rx.header[0], rx.header[1], rx.header[2], my1, my2,
           ur, rpt1, rpt2);
}

static void on_bit(void *ctx, int bit)
{
    (void)ctx;
    if (bit == DSTAR_DEMOD_LOST) {
        printf("demod: lost\n");
        dstar_rx_reset(&rx);
        return;
    }
    if (bits_out) {
        fprintf(bits_out, "%d\n", bit);
    }
    switch (dstar_rx_bit(&rx, bit)) {
    case DSTAR_RX_HEADER:
        print_header("header");
        header_seen = rx.header_ok;
        if (rx.header_ok && !call_active) {
            call_active = 1;
            calls++;
            printf("call begins (header), frame %u\n", rx.frames);
        }
        break;
    case DSTAR_RX_VOICE: {
        int just_in = (rx.voice_n + 20) % 21;
        uint8_t d49[49];
        int sure = (just_in == 1) && (rx.late_sync_errors == 0) && (ambe_dstar_decode_frame(rx.voice, d49) <= 1);
        if (!call_active && (header_seen || ((just_in == 0) && rx.sync_ok) || sure)) {
            call_active = 1;
            calls++;
            printf("call begins (late), frame %u\n", rx.frames);
        }
        if (call_active) {
            played++;
        }
        int16_t pcm[AMBE_N];
        int kind = ambe_dec_frame_dstar(&dec, rx.voice, pcm);
        if (pcm_out) {
            fwrite(pcm, 2, AMBE_N, pcm_out);
        }
        voice_frames++;
        int n = (rx.voice_n + 20) % 21; // the frame just in
        if (n == 0) {
            printf("frame %u: sync %s, ambe ", rx.frames, rx.sync_ok ? "ok" : "MISSED");
            for (int i = 0; i < 9; i++) {
                printf("%02x", rx.voice[i]);
            }
            printf(" %c\n", kind);
        }
        if (rx.header_resent) {
            print_header("header resent");
        }
        if (rx.msg_new) {
            printf("message: \"%s\"\n", rx.msg);
        }
        break;
    }
    case DSTAR_RX_END:
        printf("end of transmission after %u frames\n", rx.frames);
        break;
    case DSTAR_RX_LOST:
        printf("lost (data syncs missed)\n");
        break;
    default:
        break;
    }
}

/* A transmission as dstar_radio.c's transmit() makes it, from 8 kHz PCM: the bit sync, the frame sync, the header,
   the voice frames (our encoder) with their slow data, the end pattern; out: the bits, one a line (dstar/py/synth.py
   --bits), and the frame file (DSTARH / DSTARD lines, for the hotspot) */
static int tx(const char *in, const char *bits_path, const char *frames_path, const char *my1, const char *msg)
{
    FILE *fi = fopen(in, "rb"), *fb = fopen(bits_path, "w"), *ff = fopen(frames_path, "w");
    if (!fi || !fb || !ff) {
        fprintf(stderr, "cannot open files\n");
        return 1;
    }
    static uint8_t bits[DSTAR_HEADER_BITS];
    uint8_t h[DSTAR_HEADER_BYTES];
    dstar_header_make(h, my1, "", "CQCQCQ", "DIRECT", "DIRECT");
    for (int i = 0; i < 64; i++) {
        fprintf(fb, "%d\n", !(i & 1));
    }
    for (int i = 0; i < DSTAR_SYNC_BITS; i++) {
        fprintf(fb, "%d\n", dstar_frame_sync[i]);
    }
    dstar_header_encode(h, bits);
    for (int i = 0; i < DSTAR_HEADER_BITS; i++) {
        fprintf(fb, "%d\n", bits[i]);
    }
    fprintf(ff, "DSTARH 41 ");
    for (int i = 0; i < DSTAR_HEADER_BYTES; i++) {
        fprintf(ff, "%02X", h[i]);
    }
    fprintf(ff, "\n");
    static ambe_encoder enc;
    ambe_enc_init_dstar(&enc);
    int16_t pcm[AMBE_N];
    uint32_t n = 0;
    while (fread(pcm, 2, AMBE_N, fi) == AMBE_N) {
        uint8_t frame[12];
        if (!ambe_enc_frame(&enc, pcm, frame)) {
            continue;
        }
        dstar_tx_slow_data(h, msg, n, &frame[9]);
        dstar_bits_of(frame, 12, bits);
        for (int i = 0; i < DSTAR_FRAME_BITS; i++) {
            fprintf(fb, "%d\n", bits[i]);
        }
        fprintf(ff, "DSTARD 12 ");
        for (int i = 0; i < 12; i++) {
            fprintf(ff, "%02X", frame[i]);
        }
        fprintf(ff, "\n");
        n++;
    }
    for (int i = 0; i < DSTAR_END_BITS; i++) {
        fprintf(fb, "%d\n", dstar_end_pattern[i]);
    }
    printf("%u voice frames\n", n);
    fclose(fi);
    fclose(fb);
    fclose(ff);
    return 0;
}

int main(int argc, char **argv)
{
    if ((argc >= 6) && !strcmp(argv[1], "tx")) {
        return tx(argv[2], argv[3], argv[4], argv[5], (argc > 6) ? argv[6] : NULL);
    }
    if ((argc < 3) || strcmp(argv[1], "rx")) {
        fprintf(stderr, "usage: dstar_test rx in.raw [out.raw] [bits.txt]\n"
                        "       dstar_test tx in.raw bits.txt frames.txt MY1 [message]\n");
        return 2;
    }
    FILE *f = fopen(argv[2], "rb");
    if (!f) {
        fprintf(stderr, "cannot open %s\n", argv[2]);
        return 1;
    }
    pcm_out = (argc > 3) ? fopen(argv[3], "wb") : NULL;
    bits_out = (argc > 4) ? fopen(argv[4], "w") : NULL;
    static dstar_demod dm;
    dstar_demod_init(&dm, on_bit, NULL);
    dstar_rx_init(&rx);
    ambe_dec_init(&dec);
    int16_t x[256];
    size_t n;
    while ((n = fread(x, 2, 256, f)) > 0) {
        dstar_demod_samples(&dm, x, (int)n);
    }
    printf("demod: %u syncs, %u lost, %u bits; rx: %u headers (%u bad), %u frames, %u syncs missed, %u lost, "
           "%u ends, %u resent; voice frames decoded %ld\n",
           dm.syncs, dm.lost, dm.bits, rx.headers, rx.headers_bad, rx.frames, rx.syncs_missed, rx.lost, rx.ends,
           rx.resent, voice_frames);
    printf("calls %ld, frames played %ld (the radio's rules; its 300 ms timeout not modelled)\n", calls, played);
    return 0;
}
