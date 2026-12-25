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

// A QR code of a short text (ISO/IEC 18004), for a phone's camera: byte mode, error correction level M (15 %),
// versions 1 to 6 (21 to 41 modules a side, up to 106 bytes), the mask of the lowest penalty. Our own encoder.
#ifndef QR_H
#define QR_H

#include <stdbool.h>
#include <stdint.h>

#define QR_VERSION_MAX 6
#define QR_SIZE_MAX    (17 + (4 * QR_VERSION_MAX)) // 41 modules
#define QR_BYTES_MAX   106                         // version 6, level M, byte mode
#define QR_ROW_BYTES   ((QR_SIZE_MAX + 7) / 8)

typedef struct {
    uint8_t size;                                 // modules a side; 0: none (the text too long)
    uint8_t dark[QR_SIZE_MAX][QR_ROW_BYTES];      // row y, bit x % 8 of byte x / 8: dark
} qr_code_t;

// The smallest version that holds text; false (size 0) when it is longer than QR_BYTES_MAX
bool qr_encode(const char *text, qr_code_t *qr);

static inline bool qr_dark(const qr_code_t *qr, int x, int y)
{
    return (qr->dark[y][x >> 3] >> (x & 7)) & 1;
}

#endif
