// DMR Enhanced Privacy: see dmr_ep.h (read its note on the sources first)
#include <string.h>

#include "dmr_ep.h"

void dmr_ep_rc4(const uint8_t *key, size_t key_len, size_t drop, uint8_t *out, size_t n)
{
    uint8_t s[256], i = 0, j = 0, t;

    for (int k = 0; k < 256; k++) {
        s[k] = (uint8_t)k;
    }
    for (int k = 0; k < 256; k++) {
        j = (uint8_t)(j + s[k] + key[(size_t)k % key_len]);
        t = s[k];
        s[k] = s[j];
        s[j] = t;
    }
    i = j = 0;
    for (size_t c = 0; c < drop + n; c++) {
        i++;
        j = (uint8_t)(j + s[i]);
        t = s[i];
        s[i] = s[j];
        s[j] = t;
        if (c >= drop) {
            out[c - drop] = s[(uint8_t)(s[i] + s[j])];
        }
    }
}

static void make_keystream(dmr_ep_t *ep)
{
    memset(ep->ks, 0, sizeof(ep->ks));
    if (ep->alg == DMR_EP_ARC4) {
        uint8_t k[9];

        memcpy(k, ep->key, DMR_EP_KEY_BYTES);
        for (int i = 0; i < 4; i++) {
            k[5 + i] = (uint8_t)(ep->mi >> (24 - 8 * i));
        }
        dmr_ep_rc4(k, sizeof(k), 256, ep->ks, 7 * DMR_EP_FRAMES);
    } else if (ep->alg == DMR_EP_ARC4_HYTERA) {
        uint8_t raw[111], mi5[5];

        dmr_ep_rc4(ep->key, DMR_EP_KEY_BYTES, 0, raw, sizeof(raw));
        for (int i = 0; i < 5; i++) {
            mi5[i] = (uint8_t)(ep->mi >> (32 - 8 * i));
        }
        for (size_t i = 0; i < sizeof(raw); i++) {
            ep->ks[i] = raw[i] ^ ep->key[i % 5] ^ mi5[i % 5];
        }
    }
}

void dmr_ep_init(dmr_ep_t *ep, uint8_t alg, const uint8_t key[DMR_EP_KEY_BYTES], uint64_t mi)
{
    ep->alg = alg;
    memcpy(ep->key, key, DMR_EP_KEY_BYTES);
    ep->mi = (alg == DMR_EP_ARC4_HYTERA) ? (mi & 0xFFFFFFFFFFULL) : (mi & 0xFFFFFFFFULL);
    make_keystream(ep);
}

uint32_t dmr_ep_mi_next_arc4(uint32_t mi)
{
    // C(x) = x^32 + x^4 + x^2 + 1, run 32 steps: the superframe's step
    for (int i = 0; i < 32; i++) {
        uint32_t bit = ((mi >> 31) ^ (mi >> 3) ^ (mi >> 1)) & 1u;
        mi = (mi << 1) | bit;
    }
    return mi;
}

uint64_t dmr_ep_mi_next_hytera(uint64_t mi)
{
    static const uint8_t taps[5] = {0x12, 0x24, 0x48, 0x22, 0x14};
    uint8_t b[5];
    uint64_t r = 0;

    for (int i = 0; i < 5; i++) {
        b[i] = (uint8_t)(mi >> (32 - 8 * i));
    }
    for (int i = 0; i < 5; i++) { // each byte on its own: shifted left, its top bit back in at the bottom
        uint8_t top = (uint8_t)(b[i] >> 7);

        b[i] = (uint8_t)(b[i] << 1);
        if (top) {
            b[i] ^= taps[i];
        }
        b[i] |= top;
        r = (r << 8) | b[i];
    }
    return r;
}

void dmr_ep_next_superframe(dmr_ep_t *ep)
{
    if (ep->alg == DMR_EP_ARC4) {
        ep->mi = dmr_ep_mi_next_arc4((uint32_t)ep->mi);
    } else if (ep->alg == DMR_EP_ARC4_HYTERA) {
        ep->mi = dmr_ep_mi_next_hytera(ep->mi);
    }
    make_keystream(ep);
}

void dmr_ep_xor_frame(const dmr_ep_t *ep, unsigned frame, uint8_t d49[49])
{
    unsigned first;

    if (frame >= DMR_EP_FRAMES) {
        return;
    }
    if (ep->alg == DMR_EP_ARC4) {
        first = frame * 56; // 7 bytes a frame, the last 7 bits unused
    } else if (ep->alg == DMR_EP_ARC4_HYTERA) {
        first = frame * 49;
    } else {
        return;
    }
    for (unsigned i = 0; i < 49; i++) {
        unsigned b = first + i;

        d49[i] ^= (uint8_t)((ep->ks[b >> 3] >> (7 - (b & 7))) & 1u);
    }
}

// ---- the IV in the voice ----

uint8_t dmr_ep_crc4(uint32_t iv)
{
    uint8_t crc = 0;

    for (int i = 31; i >= 0; i--) {
        uint8_t in = (uint8_t)((iv >> i) & 1u), top = (uint8_t)((crc >> 3) & 1u);

        crc = (uint8_t)((crc << 1) & 0xF);
        if (top ^ in) {
            crc ^= 0x3; // x^4 + x + 1
        }
    }
    return (uint8_t)(crc ^ 0xF);
}

static unsigned parity(uint32_t v)
{
    v ^= v >> 16;
    v ^= v >> 8;
    v ^= v >> 4;
    v ^= v >> 2;
    v ^= v >> 1;
    return v & 1u;
}

// The 12 parity bits of a Golay (24,12) word of 12 data bits: the 11 of the cyclic (23,12) code (generator
// x^11+x^10+x^6+x^5+x^4+x^2+1), then the overall even parity
static uint16_t golay_parity(uint16_t d)
{
    uint32_t v = (uint32_t)d << 11;
    uint16_t p;

    for (int i = 22; i >= 11; i--) {
        if (v & (1u << i)) {
            v ^= (uint32_t)0xC75 << (i - 11);
        }
    }
    p = (uint16_t)(v & 0x7FF);
    return (uint16_t)((p << 1) | (parity(d) ^ parity(p)));
}

// What the radios measured send (RadioFoundry's on-air work on AES calls, docs/spec/dmr-voice.md 5.1): parity bits 9 and 0
// of the word are toggled when the data word masked with 0x0DC has odd parity
static uint16_t golay_parity_air(uint16_t d)
{
    uint16_t p = golay_parity(d);

    if (parity(d & 0x0DCu)) {
        p ^= 0x201;
    }
    return p;
}

// Is the 24-bit word (data in the top 12 bits, parity in the low 12) a word of the radios' form or of the plain code?
static bool golay_word_ok(uint32_t w, uint16_t *data)
{
    uint16_t d = (uint16_t)((w >> 12) & 0xFFF), p = (uint16_t)(w & 0xFFF);

    if (golay_parity_air(d) == p || golay_parity(d) == p) {
        *data = d;
        return true;
    }
    return false;
}

// The data of the word nearest to (d, p) with at most max_errors flipped bits (0 - 3), the fewest flips first. The radios'
// form (minimum distance 6) corrects 2 errors for sure, the plain Golay 3. This runs in the receiver's task once a
// superframe a word: with max_errors 0 or 1 it costs about 50 parity calculations, with 3 about 4600 (the tests only);
// a search over all 4096 words, as there was, took tens of milliseconds there, and the voice stopped following
static bool golay_decode(uint16_t d, uint16_t p, unsigned max_errors, uint16_t *out)
{
    uint32_t w = ((uint32_t)d << 12) | p;

    if (golay_word_ok(w, out)) {
        return true;
    }
    for (unsigned i = 0; (max_errors >= 1) && (i < 24); i++) {
        if (golay_word_ok(w ^ (1u << i), out)) {
            return true;
        }
    }
    for (unsigned i = 0; (max_errors >= 2) && (i < 24); i++) {
        for (unsigned j = i + 1; j < 24; j++) {
            if (golay_word_ok(w ^ (1u << i) ^ (1u << j), out)) {
                return true;
            }
        }
    }
    for (unsigned i = 0; (max_errors >= 3) && (i < 24); i++) {
        for (unsigned j = i + 1; j < 24; j++) {
            for (unsigned k = j + 1; k < 24; k++) {
                if (golay_word_ok(w ^ (1u << i) ^ (1u << j) ^ (1u << k), out)) {
                    return true;
                }
            }
        }
    }
    return false;
}

static void put_nibble(uint8_t d49[49], unsigned v)
{
    d49[48] = (uint8_t)((v >> 3) & 1u);
    d49[47] = (uint8_t)((v >> 2) & 1u);
    d49[46] = (uint8_t)((v >> 1) & 1u);
    d49[45] = (uint8_t)(v & 1u);
}

static unsigned get_nibble(const uint8_t d49[49])
{
    return ((unsigned)(d49[48] & 1u) << 3) | ((unsigned)(d49[47] & 1u) << 2) | ((unsigned)(d49[46] & 1u) << 1) | (d49[45] & 1u);
}

// Burst b (0..5, A..F), frame k (0..2) of it is frame 3 * b + k. The word of position k is 12 bits of the 36 (IV and
// CRC-4) and its Golay parity; burst b sends the nibble of that 24-bit word a burst (A the top), so A..C carry the data
// and D..F the parity
void dmr_ep_iv_embed_frame(uint32_t iv, unsigned burst, unsigned k, uint8_t d49[49])
{
    uint64_t vec = ((uint64_t)iv << 4) | dmr_ep_crc4(iv);
    uint16_t w;
    uint32_t word;

    if (burst > 5 || k > 2) {
        return;
    }
    w = (uint16_t)((vec >> (24 - 12 * k)) & 0xFFF);
    word = ((uint32_t)w << 12) | golay_parity_air(w);
    put_nibble(d49, (word >> (4 * (5 - burst))) & 0xF);
}

void dmr_ep_iv_embed(uint32_t iv, uint8_t d49[DMR_EP_FRAMES][49])
{
    for (unsigned b = 0; b < 6; b++) {
        for (unsigned k = 0; k < 3; k++) {
            dmr_ep_iv_embed_frame(iv, b, k, d49[3 * b + k]);
        }
    }
}

bool dmr_ep_iv_extract_nibbles(const uint8_t nib[DMR_EP_FRAMES], unsigned max_errors, uint32_t *iv)
{
    uint64_t vec = 0, par = 0, fixed = 0;

    for (int k = 0; k < 3; k++) {
        for (int b = 0; b < 3; b++) {
            int n = 3 * k + b;

            vec |= (uint64_t)(nib[3 * b + k] & 0xFu) << (32 - 4 * n);
            par |= (uint64_t)(nib[3 * (b + 3) + k] & 0xFu) << (32 - 4 * n);
        }
    }
    for (int j = 0; j < 3; j++) {
        uint16_t w;

        if (!golay_decode((uint16_t)((vec >> (24 - 12 * j)) & 0xFFF), (uint16_t)((par >> (24 - 12 * j)) & 0xFFF), max_errors, &w)) {
            return false;
        }
        fixed = (fixed << 12) | w;
    }
    if ((fixed & 0xF) != dmr_ep_crc4((uint32_t)(fixed >> 4))) {
        return false;
    }
    *iv = (uint32_t)(fixed >> 4);
    return true;
}

bool dmr_ep_iv_extract(const uint8_t d49[DMR_EP_FRAMES][49], uint32_t *iv)
{
    uint8_t nib[DMR_EP_FRAMES];

    for (int f = 0; f < DMR_EP_FRAMES; f++) {
        nib[f] = (uint8_t)get_nibble(d49[f]);
    }
    return dmr_ep_iv_extract_nibbles(nib, 3, iv);
}

// ---- burst F's field ----

// Hamming (15,11,3), ETSI TS 102 361-1 B.3.5: the parity bits from the data bits d0 (first) .. d10
static unsigned hamming15113(unsigned data)
{
    unsigned d[11], p;

    for (int i = 0; i < 11; i++) {
        d[i] = (data >> (10 - i)) & 1u;
    }
    p = ((d[0] ^ d[1] ^ d[2] ^ d[3] ^ d[5] ^ d[7] ^ d[8]) << 3) | ((d[1] ^ d[2] ^ d[3] ^ d[4] ^ d[6] ^ d[8] ^ d[9]) << 2) |
        ((d[2] ^ d[3] ^ d[4] ^ d[5] ^ d[7] ^ d[9] ^ d[10]) << 1) | (d[0] ^ d[1] ^ d[2] ^ d[4] ^ d[6] ^ d[7] ^ d[10]);
    return (data << 4) | p;
}

uint32_t dmr_ep_burst_f_field(uint8_t alg, uint8_t key_id)
{
    unsigned cw = hamming15113(((unsigned)key_id << 3) | (alg & 7u)), row = (cw << 1) | parity(cw);
    uint32_t field = 0;

    for (int j = 0; j < 16; j++) { // each row bit twice, at index 2j and 2j + 1 times 17 mod 32 (B.3)
        uint32_t bit = (row >> (15 - j)) & 1u;

        field |= bit << (31 - ((2 * j * 17) % 32));
        field |= bit << (31 - (((2 * j + 1) * 17) % 32));
    }
    return field;
}

// A 16-bit row (the Hamming (15,11,3) word and its even parity bit) -> its 11 data bits, with up to one bit corrected
static bool field_row_decode(uint16_t row, uint16_t *info)
{
    for (int flip = -1; flip < 16; flip++) {
        uint16_t r = (flip < 0) ? row : (uint16_t)(row ^ (1u << flip));
        uint16_t cw = (uint16_t)(r >> 1);

        if ((parity(cw) == (r & 1u)) && ((hamming15113(cw >> 4) & 0xFu) == (cw & 0xFu))) {
            *info = (uint16_t)(cw >> 4);
            return true;
        }
    }
    return false;
}

// Each row bit is on the air twice (burst F's field): the first copies, the second copies, one error in either is corrected
bool dmr_ep_burst_f_decode(uint32_t field, uint8_t *alg, uint8_t *key_id)
{
    uint16_t row_a = 0, row_b = 0, info;

    for (int j = 0; j < 16; j++) {
        row_a = (uint16_t)((row_a << 1) | ((field >> (31 - ((2 * j * 17) % 32))) & 1u));
        row_b = (uint16_t)((row_b << 1) | ((field >> (31 - (((2 * j + 1) * 17) % 32))) & 1u));
    }
    if (!field_row_decode(row_a, &info) && !field_row_decode(row_b, &info)) {
        return false;
    }
    *alg = (uint8_t)(info & 7u);
    *key_id = (uint8_t)(info >> 3);
    return true;
}

// ---- the PI header ----

static uint8_t pi_checksum(const uint8_t pi[10])
{
    uint8_t sum = 0;

    for (int i = 0; i < 9; i++) {
        sum = (uint8_t)(sum + pi[i]);
    }
    return (uint8_t)(0x100 - sum);
}

bool dmr_ep_pi_parse(const uint8_t pi[10], dmr_ep_pi_t *out)
{
    memset(out, 0, sizeof(*out));
    if (pi[1] == DMR_EP_MFID_ARC4 && (pi[0] == DMR_EP_ALG_ARC4 || pi[0] == 0x01)) {
        out->alg = DMR_EP_ARC4;
        out->key_id = pi[2];
        out->mi = ((uint32_t)pi[3] << 24) | ((uint32_t)pi[4] << 16) | ((uint32_t)pi[5] << 8) | pi[6];
        out->dst = ((uint32_t)pi[7] << 16) | ((uint32_t)pi[8] << 8) | pi[9];
        return true;
    }
    if (pi[1] == DMR_EP_MFID_HYTERA && pi[0] == DMR_EP_ALG_HYTERA && pi[9] == pi_checksum(pi)) {
        out->alg = DMR_EP_ARC4_HYTERA;
        out->key_id = pi[2];
        for (int i = 0; i < 5; i++) {
            out->mi = (out->mi << 8) | pi[3 + i];
        }
        return true;
    }
    return false;
}

void dmr_ep_pi_build(const dmr_ep_pi_t *in, uint8_t pi[10])
{
    memset(pi, 0, 10);
    pi[2] = in->key_id;
    if (in->alg == DMR_EP_ARC4_HYTERA) {
        pi[0] = DMR_EP_ALG_HYTERA;
        pi[1] = DMR_EP_MFID_HYTERA;
        for (int i = 0; i < 5; i++) {
            pi[3 + i] = (uint8_t)(in->mi >> (32 - 8 * i));
        }
        pi[9] = pi_checksum(pi);
    } else {
        pi[0] = DMR_EP_ALG_ARC4;
        pi[1] = DMR_EP_MFID_ARC4;
        for (int i = 0; i < 4; i++) {
            pi[3 + i] = (uint8_t)(in->mi >> (24 - 8 * i));
        }
        pi[7] = (uint8_t)(in->dst >> 16);
        pi[8] = (uint8_t)(in->dst >> 8);
        pi[9] = (uint8_t)in->dst;
    }
}
