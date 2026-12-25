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
 *
 * The comment's first 10 bytes "FFF.FFFMHz" (1 kHz) or "FFF.FF MHz" (10 kHz), after a data extension of 7 bytes
 * (PHGphgd, RNGrrrr, DFSshgd, CSE/SPD) and its optional "/" or space; then, a space before each: the tone (Tnnn a tone
 * sent, Cnnn CTCSS, Dnnn DCS, Toff none, 1750 a burst; lower case: narrow FM; nnn the tone without its tenths: T107
 * is 107.2), the offset (+XXX / -XXX in 10 kHz: -500 is -5 MHz) and the range (Rnnm miles, Rnnk km), any order.
 */

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include "afrs.h"
#include "codeplug.h"
#include "tones.h"

static bool digits(const char *s, int n)
{
    for (int i = 0; i < n; i++) {
        if (!isdigit((unsigned char)s[i])) {
            return false;
        }
    }
    return true;
}

static int number(const char *s, int n)
{
    int v = 0;

    for (int i = 0; i < n; i++) {
        v = (v * 10) + (s[i] - '0');
    }
    return v;
}

// A data extension's 7 bytes at s, and the "/" or space after it: their length, else 0
static int extension(const char *s)
{
    int n = 0;

    if ((strncmp(s, "PHG", 3) == 0) || (strncmp(s, "RNG", 3) == 0) || (strncmp(s, "DFS", 3) == 0)) {
        n = digits(s + 3, 4) ? 7 : 0;
    } else if (digits(s, 3) && (s[3] == '/') && digits(s + 4, 3)) {
        n = 7; // course / speed
    }
    if ((n > 0) && ((s[n] == '/') || (s[n] == ' '))) {
        n++;
    }
    return n;
}

// "439.440MHz" or "146.52 MHz" (2 or 3 digits before the point), MHz in any case: the frequency in 10 Hz units
static bool frequency(const char *s, uint32_t *rx, const char **end)
{
    int whole = digits(s, 3) ? 3 : (digits(s, 2) ? 2 : 0);
    const char *p = s + whole;
    uint32_t khz;

    if ((whole == 0) || (*p != '.')) {
        return false;
    }
    p++;
    if (digits(p, 3) && (strncasecmp(p + 3, "MHz", 3) == 0)) {
        khz = (uint32_t)number(p, 3);
        p += 6;
    } else if (digits(p, 2) && (strncasecmp(p + 2, " MHz", 4) == 0)) {
        khz = (uint32_t)number(p, 2) * 10;
        p += 6;
    } else {
        return false;
    }
    *rx = ((uint32_t)number(s, whole) * 100000u) + (khz * 100u);
    *end = p;
    return true;
}

// The CTCSS tone whose whole hertz are hz ("107": 107.2); CODEPLUG_CSS_NONE: not one
static uint16_t ctcss(int hz)
{
    for (int i = 1; i < tones_count(); i++) {
        uint16_t t = tones_at(i);

        if (!(t & TONES_DCS) && ((t / 10) == hz)) {
            return t;
        }
    }
    return CODEPLUG_CSS_NONE;
}

// One field of length n at s: true when it is one (taken into a)
static bool field(const char *s, int n, afrs_t *a)
{
    char c = s[0];
    char upper = (char)toupper((unsigned char)c);

    if ((n == 4) && ((c == '+') || (c == '-')) && digits(s + 1, 3)) {
        a->offset = number(s + 1, 3) * 1000 * ((c == '-') ? -1 : 1); // 10 kHz: 1000 x 10 Hz
        a->has_offset = true;
        return true;
    }
    if ((n == 4) && ((strncmp(s, "1750", 4) == 0) || (strncmp(s, "l750", 4) == 0))) {
        a->tone_kind = 'B';
        a->narrow = (c == 'l');
        return true;
    }
    if ((n == 4) && (upper == 'T') && (strncasecmp(s + 1, "off", 3) == 0)) {
        a->tone_kind = 'O';
        a->narrow = (c == 't');
        return true;
    }
    if ((n == 4) && ((upper == 'T') || (upper == 'C') || (upper == 'D')) && digits(s + 1, 3)) {
        if (upper == 'D') {
            for (int i = 1; i <= 3; i++) {
                if (s[i] > '7') {
                    return false; // DCS codes are octal
                }
            }
            a->tone = (uint16_t)(TONES_DCS | (((s[1] - '0') << 8) | ((s[2] - '0') << 4) | (s[3] - '0')));
        } else {
            a->tone = ctcss(number(s + 1, 3));
            if (a->tone == CODEPLUG_CSS_NONE) {
                return false;
            }
        }
        a->tone_kind = upper;
        a->narrow = (c != upper);
        return true;
    }
    if ((n >= 3) && (n <= 5) && (upper == 'R') && digits(s + 1, n - 2) &&
        ((s[n - 1] == 'm') || (s[n - 1] == 'k') || (s[n - 1] == 'M') || (s[n - 1] == 'K'))) {
        a->range = (uint16_t)number(s + 1, n - 2);
        a->range_unit = (char)tolower((unsigned char)s[n - 1]);
        return true;
    }
    return false;
}

bool afrs_parse(const char *comment, afrs_t *out)
{
    const char *p = comment;

    memset(out, 0, sizeof(*out));
    out->tone = CODEPLUG_CSS_NONE;
    if ((*p != '\0') && (strchr("]>`'", *p) != NULL)) {
        p++; // a Mic-E comment's radio type
    }
    while (*p == ' ') {
        p++;
    }
    p += extension(p);
    if (*p == '/') {
        p++; // the extension's delimiter, its 7 bytes already taken out (aprs_parse.c)
    }
    if (!frequency(p, &out->rx, &p) || !codeplug_frequency_is_valid(out->rx)) {
        return false;
    }
    // the fields after it, a space before each, until one that isn't (the comment's text)
    for (int fields = 0; (fields < 4) && (*p == ' '); fields++) {
        const char *s = p + 1;
        int n = (int)strcspn(s, " ");

        if ((n == 0) || !field(s, n, out)) {
            break;
        }
        p = s + n;
    }
    return true;
}

void afrs_format(const afrs_t *a, const char *no_offset, char *out, size_t size)
{
    char tone[12] = "";
    char offset[16];
    char letter = (char)(a->narrow ? tolower((unsigned char)a->tone_kind) : a->tone_kind);

    switch (a->tone_kind) {
        case 'T':
        case 'C':
            snprintf(tone, sizeof(tone), " %c%d.%d", letter, a->tone / 10, a->tone % 10);
            break;
        case 'D':
            snprintf(tone, sizeof(tone), " %c%03X", letter, a->tone & TONES_DCS_CODE);
            break;
        case 'O':
            snprintf(tone, sizeof(tone), " %coff", a->narrow ? 't' : 'T');
            break;
        case 'B':
            snprintf(tone, sizeof(tone), " %c750", a->narrow ? 'l' : '1');
            break;
        default:
            break;
    }
    if (!a->has_offset) {
        snprintf(offset, sizeof(offset), " %s", no_offset);
    } else if (a->offset == 0) {
        snprintf(offset, sizeof(offset), " 0"); // "-000": simplex
    } else {
        uint32_t ten_khz = (uint32_t)(((a->offset < 0) ? -a->offset : a->offset) / 1000);
        int len = snprintf(offset, sizeof(offset), " %c%lu.%02lu", (a->offset < 0) ? '-' : '+',
                           (unsigned long)(ten_khz / 100), (unsigned long)(ten_khz % 100));

        while ((len > 0) && (offset[len - 1] == '0')) { // "-5.00": "-5", "+0.60": "+0.6"
            offset[--len] = '\0';
        }
        if ((len > 0) && (offset[len - 1] == '.')) {
            offset[--len] = '\0';
        }
        snprintf(offset + len, sizeof(offset) - (size_t)len, "M");
    }
    snprintf(out, size, "%lu.%03lu%s%s", (unsigned long)(a->rx / 100000), (unsigned long)((a->rx / 100) % 1000), tone,
             offset);
}
