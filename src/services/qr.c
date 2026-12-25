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
 * OpenDMR, service: a QR code of a short text (qr.h), written from ISO/IEC 18004: the data in byte mode, Reed-Solomon
 * error correction over GF(256) (x^8 + x^4 + x^3 + x^2 + 1), the blocks interleaved, the function patterns (finders,
 * timing, one alignment pattern, the dark module), the codewords in the two-column zigzag from the bottom right, each of
 * the 8 masks scored by the standard's 4 penalty rules and the lowest kept, its format bits (BCH 15,5) in both copies.
 * Level M only and versions 1 to 6: no version information blocks (version 7 up), equal blocks in every version.
 */

#include <stdlib.h>
#include <string.h>

#include "qr.h"

// Level M, versions 1 .. 6: the data codewords, the error correction codewords of a block, the blocks
static const uint8_t DATA_CODEWORDS[QR_VERSION_MAX] = {16, 28, 44, 64, 86, 108};
static const uint8_t ECC_CODEWORDS[QR_VERSION_MAX] = {10, 16, 26, 18, 24, 16};
static const uint8_t BLOCKS[QR_VERSION_MAX] = {1, 1, 1, 2, 2, 4};

#define CODEWORDS_MAX 172 // version 6: 108 + 4 x 16
#define ECC_MAX       26  // version 3
#define BLOCKS_MAX    4

#define MAX_ABS(a, b) ((abs(a) > abs(b)) ? abs(a) : abs(b)) // the ring of a pattern's module around its centre

static qr_code_t *qr;
static int size;
static uint8_t function[QR_SIZE_MAX][QR_ROW_BYTES]; // the modules of the function patterns: no data, no mask
static uint8_t codewords[CODEWORDS_MAX];             // the data, then interleaved with the error correction
static uint8_t data[CODEWORDS_MAX];

static bool get(const uint8_t bits[][QR_ROW_BYTES], int x, int y)
{
    return (bits[y][x >> 3] >> (x & 7)) & 1;
}

static void put(uint8_t bits[][QR_ROW_BYTES], int x, int y, bool on)
{
    if (on) {
        bits[y][x >> 3] |= (uint8_t)(1u << (x & 7));
    } else {
        bits[y][x >> 3] &= (uint8_t)~(1u << (x & 7));
    }
}

static void set_function(int x, int y, bool dark)
{
    if ((x >= 0) && (y >= 0) && (x < size) && (y < size)) {
        put(qr->dark, x, y, dark);
        put(function, x, y, true);
    }
}

// ---- the function patterns

// A finder (7 x 7, centre 3 x 3) with its light separator around it, centred at cx, cy
static void finder(int cx, int cy)
{
    for (int dy = -4; dy <= 4; dy++) {
        for (int dx = -4; dx <= 4; dx++) {
            int d = MAX_ABS(dx, dy);

            set_function(cx + dx, cy + dy, (d != 2) && (d != 4));
        }
    }
}

// The format information: level M (00) and the mask, BCH(15,5) with 0x537, masked with 0x5412, in its two copies;
// the dark module beside the bottom left one
static void format(int mask)
{
    uint32_t value = (uint32_t)mask; // level M: 00
    uint32_t rem = value;
    uint32_t bits;

    for (int i = 0; i < 10; i++) {
        rem = (rem << 1) ^ ((rem >> 9) * 0x537u);
    }
    bits = ((value << 10) | rem) ^ 0x5412u;

#define BIT(i) (((bits >> (i)) & 1u) != 0)
    for (int i = 0; i <= 5; i++) {
        set_function(8, i, BIT(i));
    }
    set_function(8, 7, BIT(6));
    set_function(8, 8, BIT(7));
    set_function(7, 8, BIT(8));
    for (int i = 9; i < 15; i++) {
        set_function(14 - i, 8, BIT(i));
    }
    for (int i = 0; i < 8; i++) {
        set_function(size - 1 - i, 8, BIT(i));
    }
    for (int i = 8; i < 15; i++) {
        set_function(8, size - 15 + i, BIT(i));
    }
#undef BIT
    set_function(8, size - 8, true);
}

static void function_patterns(int version)
{
    for (int i = 0; i < size; i++) { // timing
        set_function(6, i, (i % 2) == 0);
        set_function(i, 6, (i % 2) == 0);
    }
    finder(3, 3);
    finder(size - 4, 3);
    finder(3, size - 4);
    if (version >= 2) { // one alignment pattern up to version 6, its centre 7 modules in from the bottom right
        for (int dy = -2; dy <= 2; dy++) {
            for (int dx = -2; dx <= 2; dx++) {
                set_function(size - 7 + dx, size - 7 + dy, MAX_ABS(dx, dy) != 1);
            }
        }
    }
    format(0); // reserved now, written with the mask chosen at the end
}

// ---- the codewords

static uint8_t gf_mul(uint8_t a, uint8_t b)
{
    uint8_t product = 0;

    while (b) {
        if (b & 1) {
            product ^= a;
        }
        a = (uint8_t)((a << 1) ^ ((a & 0x80) ? 0x1D : 0)); // x^8 = x^4 + x^3 + x^2 + 1
        b >>= 1;
    }
    return product;
}

// The error correction of a block: the remainder of block(x) * x^n divided by the generator (x - a^0) .. (x - a^n-1)
static void reed_solomon(const uint8_t *block, int length, uint8_t *ecc, int n)
{
    uint8_t generator[ECC_MAX + 1] = {1}; // its coefficients, the highest power first
    uint8_t root = 1;

    for (int i = 0; i < n; i++) { // times (x + a^i)
        for (int j = i + 1; j >= 1; j--) {
            generator[j] ^= gf_mul(generator[j - 1], root);
        }
        root = gf_mul(root, 2);
    }
    memset(ecc, 0, (size_t)n);
    for (int i = 0; i < length; i++) {
        uint8_t factor = block[i] ^ ecc[0];

        memmove(ecc, ecc + 1, (size_t)(n - 1));
        ecc[n - 1] = 0;
        for (int j = 0; j < n; j++) {
            ecc[j] ^= gf_mul(generator[j + 1], factor);
        }
    }
}

// Byte mode: 0100, the length in 8 bits, the bytes, up to 4 zero bits, zeros to the byte, then EC 11 EC 11 ..
static void data_codewords(const char *text, int length, int capacity)
{
    int bit = 0;

#define APPEND(value, count)                                                                                       \
    for (int b_ = (count) - 1; b_ >= 0; b_--, bit++) {                                                             \
        if (((value) >> b_) & 1) {                                                                                 \
            data[bit >> 3] |= (uint8_t)(0x80u >> (bit & 7));                                                       \
        }                                                                                                          \
    }
    memset(data, 0, sizeof(data));
    APPEND(4, 4);
    APPEND(length, 8);
    for (int i = 0; i < length; i++) {
        APPEND((uint8_t)text[i], 8);
    }
#undef APPEND
    bit += 4; // the terminator (fewer when full: the zeros of the last byte cover it)
    for (int i = (bit + 7) / 8, pad = 0xEC; i < capacity; i++, pad ^= (0xEC ^ 0x11)) {
        data[i] = (uint8_t)pad;
    }
}

// The blocks' codewords, then their error correction, a codeword of each block in turn
static int interleave(int version)
{
    static uint8_t ecc[BLOCKS_MAX][ECC_MAX];
    int blocks = BLOCKS[version - 1];
    int length = DATA_CODEWORDS[version - 1] / blocks;
    int n = ECC_CODEWORDS[version - 1];
    int out = 0;

    for (int b = 0; b < blocks; b++) {
        reed_solomon(&data[b * length], length, ecc[b], n);
    }
    for (int i = 0; i < length; i++) {
        for (int b = 0; b < blocks; b++) {
            codewords[out++] = data[(b * length) + i];
        }
    }
    for (int i = 0; i < n; i++) {
        for (int b = 0; b < blocks; b++) {
            codewords[out++] = ecc[b][i];
        }
    }
    return out;
}

// In pairs of columns from the right (the timing column skipped), up then down; the remainder bits left light
static void place(int count)
{
    int bit = 0;

    for (int right = size - 1; right >= 1; right -= 2) {
        if (right == 6) {
            right = 5;
        }
        for (int v = 0; v < size; v++) {
            bool upward = ((right + 1) & 2) == 0;
            int y = upward ? (size - 1 - v) : v;

            for (int j = 0; j < 2; j++) {
                int x = right - j;

                if (!get(function, x, y) && (bit < (count * 8))) {
                    put(qr->dark, x, y, (codewords[bit >> 3] >> (7 - (bit & 7))) & 1);
                    bit++;
                }
            }
        }
    }
}

// ---- the mask

static bool masked(int mask, int x, int y)
{
    switch (mask) {
    case 0: return ((x + y) % 2) == 0;
    case 1: return (y % 2) == 0;
    case 2: return (x % 3) == 0;
    case 3: return ((x + y) % 3) == 0;
    case 4: return (((x / 3) + (y / 2)) % 2) == 0;
    case 5: return (((x * y) % 2) + ((x * y) % 3)) == 0;
    case 6: return ((((x * y) % 2) + ((x * y) % 3)) % 2) == 0;
    default: return ((((x + y) % 2) + ((x * y) % 3)) % 2) == 0;
    }
}

static void apply_mask(int mask) // twice: undone
{
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            if (!get(function, x, y) && masked(mask, x, y)) {
                put(qr->dark, x, y, !get(qr->dark, x, y));
            }
        }
    }
}

// A module of row (or column) line at i; outside the symbol: light
static bool line_module(bool column, int line, int i)
{
    if ((i < 0) || (i >= size)) {
        return false;
    }
    return column ? get(qr->dark, line, i) : get(qr->dark, i, line);
}

// Rules 1 (runs of 5 or more: 3 + the length over 5) and 3 (1:1:3:1:1 with 4 light on a side: 40) along a line
static int line_penalty(bool column, int line)
{
    static const bool FINDER[7] = {true, false, true, true, true, false, true};
    int penalty = 0;
    int run = 1;

    for (int i = 1; i <= size; i++) {
        if ((i < size) && (line_module(column, line, i) == line_module(column, line, i - 1))) {
            run++;
            continue;
        }
        if (run >= 5) {
            penalty += 3 + (run - 5);
        }
        run = 1;
    }
    for (int i = 0; i + 7 <= size; i++) {
        bool before = true;
        bool after = true;
        bool match = true;

        for (int j = 0; (j < 7) && match; j++) {
            match = line_module(column, line, i + j) == FINDER[j];
        }
        if (!match) {
            continue;
        }
        for (int j = 1; j <= 4; j++) {
            before = before && !line_module(column, line, i - j);
            after = after && !line_module(column, line, i + 6 + j);
        }
        penalty += (before || after) ? 40 : 0;
    }
    return penalty;
}

static int penalty(void)
{
    int total = 0;
    int dark = 0;

    for (int i = 0; i < size; i++) {
        total += line_penalty(false, i) + line_penalty(true, i);
    }
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            bool d = get(qr->dark, x, y);

            dark += d ? 1 : 0;
            if ((x < (size - 1)) && (y < (size - 1)) && (d == get(qr->dark, x + 1, y)) &&
                (d == get(qr->dark, x, y + 1)) && (d == get(qr->dark, x + 1, y + 1))) {
                total += 3; // rule 2: a 2 x 2 block of one colour
            }
        }
    }
    // rule 4: 10 for each full 5 % the dark modules are away from half
    total += 10 * ((abs((dark * 20) - (size * size * 10)) + (size * size) - 1) / (size * size) - 1);
    return total;
}

bool qr_encode(const char *text, qr_code_t *code)
{
    int length = (int)strlen(text);
    int version = 1;
    int best = 0;
    int lowest = 0;

    memset(code, 0, sizeof(*code));
    while ((version <= QR_VERSION_MAX) && ((2 + length) > DATA_CODEWORDS[version - 1])) {
        version++; // 4 + 8 bits of header: 1.5 codewords, the terminator in the rest
    }
    if (version > QR_VERSION_MAX) {
        return false;
    }
    qr = code;
    size = 17 + (4 * version);
    memset(function, 0, sizeof(function));
    function_patterns(version);
    data_codewords(text, length, DATA_CODEWORDS[version - 1]);
    place(interleave(version));

    for (int mask = 0; mask < 8; mask++) {
        int score;

        apply_mask(mask);
        format(mask);
        score = penalty();
        if ((mask == 0) || (score < lowest)) {
            lowest = score;
            best = mask;
        }
        apply_mask(mask);
    }
    apply_mask(best);
    format(best);
    code->size = (uint8_t)size;
    return true;
}
