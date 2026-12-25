/* The firmware's SSTV decoder (src/services/sstv_demod.c) on the PC: int16 samples (8 kHz, little endian) from a
   file, each image out as a PPM at its mode's own size (OUT_PREFIX + n + .ppm, made by sstv_line_rgb() from the
   records as the radio keeps them), a line on stdout per image: mode, frames read, complete, sync quality, offset.
   Built by tools/sstv/sstv_c_check.py. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sstv_demod.h"

#define FRAMES_MAX 308

static uint8_t records[FRAMES_MAX][SSTV_RECORD_MAX];
static uint8_t have[FRAMES_MAX];
static int images, frames_got;
static const sstv_mode_info *mode;
static const char *prefix;
static sstv_demod d;

static void on_start(void *ctx, sstv_mode m, int16_t offset)
{
    (void)ctx;
    (void)offset;
    mode = sstv_mode_get(m);
    frames_got = 0;
    memset(have, 0, sizeof(have));
    memset(records, 128, sizeof(records));
}

static void on_frame(void *ctx, int frame, const uint8_t *record)
{
    (void)ctx;
    if (frame >= 0 && frame < FRAMES_MAX) {
        memcpy(records[frame], record, mode->record);
        have[frame] = 1;
        frames_got++;
    }
}

static void on_end(void *ctx, bool complete)
{
    char name[512];
    static uint8_t row[800 * 3];
    (void)ctx;
    snprintf(name, sizeof(name), "%s%d.ppm", prefix, images);
    FILE *f = fopen(name, "wb");
    if (f) {
        fprintf(f, "P6\n%d %d\n255\n", mode->cols, mode->lines);
        for (int y = 0; y < mode->lines; y++) {
            int k = y / mode->lines_frame;
            const uint8_t *pair = (mode->colour == SSTV_COLOUR_ROBOT36) ? records[k ^ 1] : NULL;
            sstv_line_rgb(mode, y, records[k], pair, 0, 256, mode->cols, row);
            fwrite(row, 3, mode->cols, f);
        }
        fclose(f);
    }
    printf("%s %d %d %d %d\n", mode->name, frames_got, complete ? 1 : 0, d.sync_quality, d.offset);
    images++;
}

int main(int argc, char **argv)
{
    if (argc < 3) {
        return 2;
    }
    FILE *in = fopen(argv[1], "rb");
    int16_t buf[8];
    size_t n;

    if (!in) {
        return 1;
    }
    prefix = argv[2];
    sstv_demod_init(&d, on_start, on_frame, on_end, NULL);
    while ((n = fread(buf, 2, 8, in)) > 0) { /* 8 at a time, as the radio's 1 ms reads */
        sstv_demod_samples(&d, buf, (int)n);
    }
    sstv_demod_stop(&d);
    fprintf(stderr, "struct %u bytes\n", (unsigned)sizeof(d));
    return 0;
}
