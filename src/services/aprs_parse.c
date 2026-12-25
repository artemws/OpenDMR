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
 * OpenDMR, service: APRS packet parsing (aprs_parse.h). Formats from APRS 1.0.1: chapter 8 (uncompressed), 9
 * (compressed), 10 (Mic-E), 14 (messages), 16 (status).
 */

#include <string.h>

#include "aprs_parse.h"

#define ADDRESS 7

// p (n octets) starts with s
static bool starts(const uint8_t *p, int n, const char *s)
{
    int k = (int)strlen(s);

    return (n >= k) && !memcmp(p, s, (size_t)k);
}

static bool is_digit(uint8_t c)
{
    return (c >= '0') && (c <= '9');
}

// An address's callsign and SSID as text
static void call_text(const uint8_t *a, char out[APRS_CALL_MAX])
{
    int n = 0;
    int ssid = (a[6] >> 1) & 0x0F;

    for (int i = 0; i < 6; i++) {
        char c = (char)(a[i] >> 1);

        if (c != ' ') {
            out[n++] = c;
        }
    }
    if (ssid) {
        out[n++] = '-';
        if (ssid >= 10) {
            out[n++] = '1';
        }
        out[n++] = (char)('0' + (ssid % 10));
    }
    out[n] = 0;
}

// The text from p (n octets) into out: control characters end it, cut on a whole UTF-8 character
static void text_copy(char out[APRS_TEXT_MAX], const uint8_t *p, int n)
{
    int k = 0;

    while ((k < n) && (k < (APRS_TEXT_MAX - 1)) && (p[k] >= 0x20) && (p[k] != 0x7F)) {
        k++;
    }
    if ((k == (APRS_TEXT_MAX - 1)) && (k < n)) {
        while ((k > 0) && ((p[k] & 0xC0) == 0x80)) { // not in the middle of a character
            k--;
        }
    }
    while ((k > 0) && (p[k - 1] == ' ')) {
        k--;
    }
    memcpy(out, p, (size_t)k);
    out[k] = 0;
}

// "DDMM.hh" (lat, 2 degree digits) / "DDDMM.hh" (lon, 3): micro degrees; spaces (position ambiguity) as 0
static bool degrees(const uint8_t *p, int deg_digits, int32_t *e6)
{
    int v[7];
    int n = deg_digits + 5;

    for (int i = 0, k = 0; i < n; i++) {
        if (i == (deg_digits + 2)) {
            if (p[i] != '.') {
                return false;
            }
            continue;
        }
        if (p[i] == ' ') {
            v[k++] = 0;
        } else if (is_digit(p[i])) {
            v[k++] = p[i] - '0';
        } else {
            return false;
        }
    }
    int32_t deg = (deg_digits == 3) ? ((v[0] * 100) + (v[1] * 10) + v[2]) : ((v[0] * 10) + v[1]);
    const int *m = &v[deg_digits];
    int32_t hundredths = (m[0] * 1000) + (m[1] * 100) + (m[2] * 10) + m[3]; // of a minute

    *e6 = (deg * 1000000) + ((hundredths * 1000) / 6); // 1/100 minute = 1e6 / 6000 micro degrees
    return (m[0] < 6) && (*e6 <= ((deg_digits == 3) ? 180000000 : 90000000)); // minutes under 60, not past the ends
}

static uint32_t base91(const uint8_t *p)
{
    uint32_t v = 0;

    for (int i = 0; i < 4; i++) {
        v = (v * 91) + (uint32_t)(p[i] - 33);
    }
    return v;
}

// The comment after a position: a data extension (course/speed, PHG, RNG, DFS: 7 characters) dropped
static void comment(aprs_packet_t *out, const uint8_t *p, int n)
{
    if ((n >= 7) && is_digit(p[0]) && is_digit(p[1]) && is_digit(p[2]) && (p[3] == '/') && is_digit(p[4]) &&
        is_digit(p[5]) && is_digit(p[6])) {
        p += 7;
        n -= 7;
    } else if ((n >= 7) && (starts(p, n, "PHG") || starts(p, n, "RNG") || starts(p, n, "DFS"))) {
        p += 7;
        n -= 7;
    }
    while ((n > 0) && (*p == ' ')) {
        p++;
        n--;
    }
    text_copy(out->text, p, n);
}

// A position (uncompressed or compressed) at p, then its comment
static bool position(aprs_packet_t *out, const uint8_t *p, int n)
{
    if ((n >= 19) && (is_digit(p[0]) || (p[0] == ' '))) { // "4903.50N/07201.75W-"
        int32_t lat;
        int32_t lon;

        if (!degrees(p, 2, &lat) || !degrees(p + 9, 3, &lon)) {
            return false;
        }
        if ((p[7] != 'N') && (p[7] != 'S') && (p[7] != 'n') && (p[7] != 's')) {
            return false;
        }
        if ((p[17] != 'E') && (p[17] != 'W') && (p[17] != 'e') && (p[17] != 'w')) {
            return false;
        }
        out->lat_e6 = ((p[7] | 0x20) == 's') ? -lat : lat;
        out->lon_e6 = ((p[17] | 0x20) == 'w') ? -lon : lon;
        out->symbol[0] = (char)p[8];
        out->symbol[1] = (char)p[18];
        out->has_position = true;
        comment(out, p + 19, n - 19);
        return true;
    }
    if (n >= 13) { // compressed: table, lat 4, lon 4 (base 91), code, course/speed 2, type
        for (int i = 1; i < 9; i++) {
            if ((p[i] < 33) || (p[i] > 123)) {
                return false;
            }
        }
        uint32_t lat = base91(p + 1);
        uint32_t lon = base91(p + 5);

        if ((lat > 68566680) || (lon > 68566680)) { // past 90 S / 180 E
            return false;
        }
        out->lat_e6 = 90000000 - (int32_t)(((int64_t)lat * 1000000) / 380926);
        out->lon_e6 = -180000000 + (int32_t)(((int64_t)lon * 1000000) / 190463);
        out->symbol[0] = (char)p[0];
        out->symbol[1] = (char)p[9];
        out->has_position = true;
        comment(out, p + 13, n - 13);
        return true;
    }
    return false;
}

// Mic-E: the latitude and flags in the destination address, the longitude and the rest in the information field
static bool mic_e(aprs_packet_t *out, const uint8_t *dest, const uint8_t *p, int n)
{
    int digit[6];

    if (n < 9) {
        return false;
    }
    for (int i = 0; i < 6; i++) {
        uint8_t c = dest[i] >> 1;

        if (is_digit(c)) {
            digit[i] = c - '0';
        } else if ((c >= 'A') && (c <= 'J')) {
            digit[i] = c - 'A';
        } else if ((c >= 'P') && (c <= 'Y')) {
            digit[i] = c - 'P';
        } else if ((c == 'K') || (c == 'L') || (c == 'Z')) {
            digit[i] = 0; // a space: position ambiguity
        } else {
            return false;
        }
    }
    bool north = (dest[3] >> 1) >= 'P';
    bool plus100 = (dest[4] >> 1) >= 'P';
    bool west = (dest[5] >> 1) >= 'P';
    int32_t lat = ((digit[0] * 10) + digit[1]) * 1000000 +
                  ((((digit[2] * 1000) + (digit[3] * 100) + (digit[4] * 10) + digit[5]) * 1000) / 6);
    int d = p[1] - 28;
    int m = p[2] - 28;
    int h = p[3] - 28;

    if (plus100) {
        d += 100;
    }
    if ((d >= 180) && (d <= 189)) {
        d -= 80;
    } else if ((d >= 190) && (d <= 199)) {
        d -= 190;
    }
    if (m >= 60) {
        m -= 60;
    }
    if ((digit[2] > 5) || (lat > 90000000) || (d < 0) || (d > 179) || (m < 0) || (m > 59) || (h < 0) || (h > 99)) {
        return false;
    }
    int32_t lon = (d * 1000000) + ((((m * 100) + h) * 1000) / 6);

    out->lat_e6 = north ? lat : -lat;
    out->lon_e6 = west ? -lon : lon;
    out->symbol[0] = (char)p[8];
    out->symbol[1] = (char)p[7];
    out->has_position = true;

    // the rest: a radio's mark first (' ' '>' ']' '`' '\''), an altitude ("xxx}"), the radio's mark at the end
    const uint8_t *t = p + 9;
    int k = n - 9;
    uint8_t first = (k > 0) ? t[0] : 0;

    if ((k > 0) && ((first == '>') || (first == ']') || (first == '`') || (first == '\'') || (first == ' '))) {
        t++;
        k--;
    }
    if ((k >= 4) && (t[3] == '}')) {
        t += 4;
        k -= 4;
    }
    if ((k >= 2) && (t[k - 2] == '_')) { // Yaesu: "_" and a model
        k -= 2;
    } else if ((k >= 1) && ((first == '>') || (first == ']')) && ((t[k - 1] == '=') || (t[k - 1] == '^'))) {
        k--; // Kenwood
    }
    text_copy(out->text, t, k);
    return true;
}

// The information field of a UI frame (no layer 3) after its addresses: destination, source, up to 8 digipeaters,
// the last with bit 0 set. Its offset, -1: not such a frame
static int information(const uint8_t *frame, int length)
{
    int a = 0;

    while (true) {
        if ((a + 1) * ADDRESS > length) {
            return -1;
        }
        if (frame[(a * ADDRESS) + 6] & 0x01) {
            break;
        }
        if (++a >= 10) {
            return -1;
        }
    }
    if (a < 1) {
        return -1;
    }
    int i = (a + 1) * ADDRESS;

    if ((i + 3 > length) || (frame[i] != 0x03) || (frame[i + 1] != 0xF0)) {
        return -1;
    }
    return i + 2;
}

static bool is_alnum(uint8_t c)
{
    return is_digit(c) || ((c >= 'A') && (c <= 'Z')) || ((c >= 'a') && (c <= 'z'));
}

// An id: all of p (n octets), 1 to 5 letters / digits; false: not one
static bool message_id(const uint8_t *p, int n, char out[APRS_MESSAGE_ID_MAX])
{
    int k = 0;

    if ((n < 1) || (n > (APRS_MESSAGE_ID_MAX - 1))) {
        return false;
    }
    for (k = 0; k < n; k++) {
        if (!is_alnum(p[k])) {
            return false;
        }
        out[k] = (char)p[k];
    }
    out[k] = 0;
    return true;
}

bool aprs_parse_message(const uint8_t *frame, int length, aprs_message_t *out)
{
    memset(out, 0, sizeof(*out));
    int i = information(frame, length);

    if (i < 0) {
        return false;
    }
    const uint8_t *p = frame + i;
    int n = length - i;

    while ((n > 0) && ((p[n - 1] == '\r') || (p[n - 1] == '\n'))) {
        n--;
    }
    if ((n < 11) || (p[0] != ':') || (p[10] != ':') || starts(p + 11, n - 11, "PARM.") ||
        starts(p + 11, n - 11, "UNIT.") || starts(p + 11, n - 11, "EQNS.") || starts(p + 11, n - 11, "BITS.")) {
        return false;
    }
    call_text(frame + ADDRESS, out->from);
    int k = 9;

    while ((k > 0) && (p[k] == ' ')) {
        k--;
    }
    if (k == 0) {
        return false;
    }
    memcpy(out->to, p + 1, (size_t)k);
    out->to[k] = 0;
    p += 11;
    n -= 11;
    if (starts(p, n, "ack") || starts(p, n, "rej")) {
        out->kind = (p[0] == 'a') ? APRS_MESSAGE_ACK : APRS_MESSAGE_REJ;
        // "ackMM", or a reply-ack's "ackMM}AA": MM
        int m = 3;

        while ((m < n) && (p[m] != '}') && (p[m] != ' ')) {
            m++;
        }
        return message_id(p + 3, m - 3, out->id);
    }
    out->kind = APRS_MESSAGE_TEXT;
    int t = 0;

    while ((t < n) && (p[t] != '{')) {
        t++;
    }
    if (t < n) { // "{MM", or a reply-ack's "{MM}AA"
        int m = t + 1;

        while ((m < n) && (p[m] != '}')) {
            m++;
        }
        if (!message_id(p + t + 1, m - t - 1, out->id)) {
            out->id[0] = 0;
        }
    }
    // the text: control characters left out, cut on a whole UTF-8 character
    int o = 0;

    for (int c = 0; (c < t) && (o < (APRS_MESSAGE_TEXT_MAX - 1)); c++) {
        if ((p[c] >= 0x20) && (p[c] != 0x7F)) {
            out->text[o++] = (char)p[c];
        }
    }
    if (o == (APRS_MESSAGE_TEXT_MAX - 1)) { // full: the last character whole or left out
        int lead = o - 1;

        while ((lead > 0) && (((uint8_t)out->text[lead] & 0xC0) == 0x80)) {
            lead--;
        }
        uint8_t c = (uint8_t)out->text[lead];
        int need = (c < 0x80) ? 1 : ((c & 0xE0) == 0xC0) ? 2 : ((c & 0xF0) == 0xE0) ? 3 : 4;

        if ((lead + need) > o) {
            o = lead;
        }
    }
    while ((o > 0) && (out->text[o - 1] == ' ')) {
        o--;
    }
    out->text[o] = 0;
    return true;
}

bool aprs_parse(const uint8_t *frame, int length, aprs_packet_t *out)
{
    memset(out, 0, sizeof(*out));
    int i = information(frame, length);

    if (i < 0) {
        return false;
    }
    call_text(frame + ADDRESS, out->call);
    const uint8_t *p = frame + i;
    int n = length - i;

    switch (p[0]) {
        case '!': // a position, no time
        case '=':
            return position(out, p + 1, n - 1);
        case '/': // a position with its time (7 characters)
        case '@':
            return (n > 8) && position(out, p + 8, n - 8);
        case '`': // Mic-E
        case '\'':
        case 0x1C:
        case 0x1D:
            return mic_e(out, frame, p, n);
        case '>': // a status; maybe with its time first ("092345z")
            if ((n >= 8) && is_digit(p[1]) && (p[7] == 'z')) {
                text_copy(out->text, p + 8, n - 8);
            } else {
                text_copy(out->text, p + 1, n - 1);
            }
            return true;
        case ':': // a message ":ADDRESSEE:text{id"; its acknowledgements and the telemetry definitions not kept
            if ((n < 11) || (p[10] != ':') || starts(p + 11, n - 11, "ack") || starts(p + 11, n - 11, "rej") ||
                starts(p + 11, n - 11, "PARM.") || starts(p + 11, n - 11, "UNIT.") || starts(p + 11, n - 11, "EQNS.") ||
                starts(p + 11, n - 11, "BITS.")) {
                return false;
            }
            {
                int k = 11;

                while ((k < n) && (p[k] != '{')) {
                    k++;
                }
                text_copy(out->text, p + 11, k - 11);
            }
            return true;
        default:
            return false;
    }
}
