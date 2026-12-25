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
 * OpenDMR, service: a repeater's frequency in an APRS comment (AFRS, WB4APR's freqspec.txt, #453).
 */

#ifndef DM32_AFRS_H
#define DM32_AFRS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// What a station's comment says of a frequency: "439.440MHz T107 -500 R25k ..." or "146.52 MHz t077 ..."
typedef struct {
    uint32_t rx;      // 10 Hz units
    int32_t offset;   // the transmit offset, 10 Hz units, when has_offset ("-500": -5 MHz; "-000": simplex)
    bool has_offset;  // none given: the region's usual one (the spec), not known here
    char tone_kind;   // 'T' a tone sent (Tnnn), 'C' CTCSS both ways, 'D' DCS both ways, 'O' none (Toff), 'B' a 1750
                      // burst; 0: none given
    uint16_t tone;    // the codeplug's: CTCSS Hz * 10, DCS TONES_DCS | octal digits; CODEPLUG_CSS_NONE
    bool narrow;      // the tone's letter in lower case: narrow FM
    uint16_t range;   // 0: none given
    char range_unit;  // 'm' miles, 'k' km
} afrs_t;

// false: the comment doesn't start with a frequency (after a data extension: PHG, RNG, DFS, course / speed)
bool afrs_parse(const char *comment, afrs_t *out);
// "439.440 T107.2 -5M", "145.500 t77.0 no offset"-like: the frequency, the tone, the offset (no_offset when none)
void afrs_format(const afrs_t *a, const char *no_offset, char *out, size_t size);

#endif
