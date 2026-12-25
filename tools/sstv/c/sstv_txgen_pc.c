/* The firmware's SSTV audio (src/services/sstv_txgen.c) on the PC: MODE_INDEX RECORDS_FILE OUT_RAW: the records
   (sstv_modes.h, frames x record bytes) as int16 samples at 8 kHz. Built by tools/sstv/sstv_c_check.py --loop. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sstv_txgen.h"

static sstv_txgen g;

int main(int argc, char **argv)
{
    if (argc < 4) {
        return 2;
    }
    int mode = atoi(argv[1]);
    FILE *in = fopen(argv[2], "rb"), *out = fopen(argv[3], "wb");
    if (!in || !out) {
        return 1;
    }
    sstv_txgen_init(&g, (sstv_mode)mode, 16000);
    const sstv_mode_info *m = sstv_mode_get((sstv_mode)mode);
    uint32_t n = 0;
    while (!sstv_txgen_done(&g)) {
        int k = sstv_txgen_wanted(&g);
        if (k >= 0) { /* as the radio's task: loaded ahead */
            fseek(in, (long)k * m->record, SEEK_SET);
            if (fread(g.rec[k & 1], 1, m->record, in) != m->record) {
                memset(g.rec[k & 1], 0, m->record);
            }
            g.ready[k & 1] = k + 1;
        }
        int16_t s = sstv_txgen_sample(&g);
        fwrite(&s, 2, 1, out);
        n++;
    }
    fprintf(stderr, "%u samples (%.3f s), late %u\n", n, n / 8000.0, (unsigned)g.late);
    return 0;
}
