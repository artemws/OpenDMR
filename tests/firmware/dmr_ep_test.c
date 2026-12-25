// src/services/dmr_ep.c: the cipher, the MI steps, the IV in the voice and the PI header against reference values
// (the keystreams and MI steps from the behaviour of an independent decoder, the CRC-4 and Golay parity from its
// tables). Build: see test_dmr_ep.py
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dmr_ep.h"

static int fails;

#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static int hexcmp(const uint8_t *p, const char *hex)
{
    char buf[3] = {0};

    for (size_t i = 0; hex[2 * i]; i++) {
        buf[0] = hex[2 * i];
        buf[1] = hex[2 * i + 1];
        if (p[i] != (uint8_t)strtoul(buf, NULL, 16)) {
            return 1;
        }
    }
    return 0;
}

static unsigned frame_bits_to_bytes(const uint8_t d49[49], uint8_t out[7])
{
    memset(out, 0, 7);
    for (int i = 0; i < 49; i++) {
        out[i >> 3] |= (uint8_t)(d49[i] << (7 - (i & 7)));
    }
    return 0;
}

static uint32_t rng = 12345;
static uint32_t rnd(void)
{
    rng = rng * 1664525u + 1013904223u;
    return rng >> 8;
}

int main(void)
{
    const uint8_t key[5] = {0x01, 0x23, 0x45, 0x67, 0x89};
    uint8_t buf[32];
    dmr_ep_t ep;

    // plain RC4 (the classic: key "Key", text "Plaintext"; RFC 6229, 40-bit key 0102030405)
    dmr_ep_rc4((const uint8_t *)"Key", 3, 0, buf, 9);
    {
        const uint8_t pt[9] = {'P', 'l', 'a', 'i', 'n', 't', 'e', 'x', 't'};
        uint8_t ct[9];

        for (int i = 0; i < 9; i++) {
            ct[i] = buf[i] ^ pt[i];
        }
        CHECK(hexcmp(ct, "BBF316E8D940AF0AD3") == 0);
    }
    {
        const uint8_t k5[5] = {1, 2, 3, 4, 5};

        dmr_ep_rc4(k5, 5, 0, buf, 16);
        CHECK(hexcmp(buf, "B2396305F03DC027CCC3524A0A1118A8") == 0);
    }

    // ARC4 (Motorola): frames 0, 1 and 17 of the first superframe, the MI steps
    dmr_ep_init(&ep, DMR_EP_ARC4, key, 0xDEADBEEF);
    CHECK(hexcmp(ep.ks, "15E4261FF526D3") == 0);
    CHECK(hexcmp(ep.ks + 7, "CF6AEDDDC31587") == 0);
    CHECK(hexcmp(ep.ks + 119, "0BAB2AECBD83ED") == 0);
    CHECK(dmr_ep_mi_next_arc4(0xDEADBEEF) == 0xD65FAFEB);
    CHECK(dmr_ep_mi_next_arc4(0xD65FAFEB) == 0x8DFFBAFA);
    dmr_ep_next_superframe(&ep);
    CHECK(ep.mi == 0xD65FAFEB);

    // Hytera Enhanced
    dmr_ep_init(&ep, DMR_EP_ARC4_HYTERA, key, 0x1122334455ULL);
    CHECK(hexcmp(ep.ks, "0B341509DD1874AA0E05C76E7C072495") == 0);
    CHECK(hexcmp(ep.ks + 100, "BEA11890960504C5644648") == 0);
    CHECK(dmr_ep_mi_next_hytera(0x1122334455ULL) == 0x22446688AAULL);

    // frames: the bits come from the right bytes, and a second XOR gives the plain back
    for (int alg = DMR_EP_ARC4; alg <= DMR_EP_ARC4_HYTERA; alg++) {
        dmr_ep_init(&ep, (uint8_t)alg, key, 0xCAFEF00D);
        for (unsigned f = 0; f < DMR_EP_FRAMES; f++) {
            uint8_t plain[49], d[49], again[49], z[49] = {0}, kbits[7];

            for (int i = 0; i < 49; i++) {
                plain[i] = (uint8_t)(rnd() & 1);
            }
            memcpy(d, plain, 49);
            dmr_ep_xor_frame(&ep, f, d);
            memcpy(again, d, 49);
            dmr_ep_xor_frame(&ep, f, again);
            CHECK(memcmp(again, plain, 49) == 0);
            dmr_ep_xor_frame(&ep, f, z); // zeros in: the keystream out
            frame_bits_to_bytes(z, kbits);
            if (alg == DMR_EP_ARC4) {
                CHECK(memcmp(kbits, ep.ks + 7 * f, 6) == 0 && (kbits[6] & 0x80) == (ep.ks[7 * f + 6] & 0x80));
            }
        }
    }
    // Hytera's frames follow each other with nothing skipped: frame 1 starts at bit 49
    dmr_ep_init(&ep, DMR_EP_ARC4_HYTERA, key, 0x1122334455ULL);
    {
        uint8_t z[49] = {0};

        dmr_ep_xor_frame(&ep, 1, z);
        CHECK(z[0] == ((ep.ks[6] >> 6) & 1u) && z[1] == ((ep.ks[6] >> 5) & 1u) && z[7] == ((ep.ks[7] >> 7) & 1u));
    }

    // the CRC-4 of the IV
    CHECK(dmr_ep_crc4(0x00000000) == 0xF);
    CHECK(dmr_ep_crc4(0xFFFFFFFF) == 0xA);
    CHECK(dmr_ep_crc4(0xDEADBEEF) == 0x5);
    CHECK(dmr_ep_crc4(0x12345678) == 0x9);

    // the IV in the voice: the layout, then through errors
    {
        // as the radios send it (parity bits 9 and 0 of a word toggled by the data word: frames 9 and 15 differ from the plain code)
        static const unsigned want[18] = {0xD, 0xD, 0xE, 0xE, 0xB, 0xF, 0xA, 0xE, 0x5, 0x3, 0x5, 0xC, 0x8, 0xE, 0xB, 0xD, 0x5, 0x3};
        uint8_t d[DMR_EP_FRAMES][49], keep[DMR_EP_FRAMES][49];
        uint32_t iv;

        for (int f = 0; f < DMR_EP_FRAMES; f++) {
            for (int i = 0; i < 49; i++) {
                d[f][i] = (uint8_t)(rnd() & 1);
            }
        }
        memcpy(keep, d, sizeof(d));
        dmr_ep_iv_embed(0xDEADBEEF, d);
        for (int f = 0; f < DMR_EP_FRAMES; f++) {
            unsigned n = ((unsigned)d[f][48] << 3) | ((unsigned)d[f][47] << 2) | ((unsigned)d[f][46] << 1) | d[f][45];

            CHECK(n == want[f]);
            CHECK(memcmp(d[f], keep[f], 45) == 0); // nothing else touched
        }
        CHECK(dmr_ep_iv_extract(d, &iv) && iv == 0xDEADBEEF);

        for (int trial = 0; trial < 300; trial++) {
            uint8_t e[DMR_EP_FRAMES][49];
            uint32_t v = ((uint32_t)rnd() << 16) ^ rnd();
            int word = (int)(rnd() % 3), nerr = (int)(rnd() % 3); // up to 2 errors in one Golay word (the radios' form's limit)

            memcpy(e, keep, sizeof(e));
            dmr_ep_iv_embed(v, e);
            for (int x = 0; x < nerr; x++) { // a data or a parity bit of that word (12 + 12 bits, 6 nibbles)
                int nib = (int)(rnd() % 3) + 3 * word, par = (int)(rnd() & 1), bit = 45 + (int)(rnd() & 3);
                int k = nib / 3, b = nib % 3, f = 3 * (b + (par ? 3 : 0)) + k;

                // (nib is 3 * k + b with k the word: word = k)
                e[f][bit] ^= 1;
            }
            CHECK(dmr_ep_iv_extract(e, &iv) && iv == v);
        }
    }

    // burst F's field (algorithm low 3 bits, key id)
    CHECK(dmr_ep_burst_f_field(1, 7) == 0x047F08BFu);
    CHECK(dmr_ep_burst_f_field(5, 0xFF) == 0xEFAEDF5Du);
    CHECK(dmr_ep_burst_f_field(1, 0) == 0x0415082Au);

    // the radios' parity form and the plain one both read back, with errors on top of either
    {
        uint8_t d[DMR_EP_FRAMES][49];
        uint32_t iv;

        memset(d, 0, sizeof(d));
        dmr_ep_iv_embed(0xDEADBEEF, d); // the air form: frames 9 and 15 carry the toggled parity
        CHECK(dmr_ep_iv_extract(d, &iv) && iv == 0xDEADBEEF);
        d[9][45] ^= 1; // an error in that word's data nibble and one in its parity
        d[12][47] ^= 1;
        CHECK(dmr_ep_iv_extract(d, &iv) && iv == 0xDEADBEEF);
    }

    // burst F's field read back, with up to 3 bit errors; the IV from the 18 nibbles
    for (unsigned alg = 0; alg < 8; alg++) {
        for (unsigned id = 0; id < 256; id += 5) {
            uint32_t f = dmr_ep_burst_f_field((uint8_t)alg, (uint8_t)id), g = f;
            uint8_t a, k;

            CHECK(dmr_ep_burst_f_decode(f, &a, &k) && a == alg && k == id);
            // one error in each copy of the row bits: bit j of the first copies, bit j' of the second
            g ^= 1u << (31 - ((2 * 3 * 17) % 32));
            g ^= 1u << (31 - (((2 * 9 + 1) * 17) % 32));
            CHECK(dmr_ep_burst_f_decode(g, &a, &k) && a == alg && k == id);
        }
    }
    {
        uint8_t nib[DMR_EP_FRAMES], d[DMR_EP_FRAMES][49];
        uint32_t iv;

        memset(d, 0, sizeof(d));
        dmr_ep_iv_embed(0x7E57AB1E, d);
        for (int f = 0; f < DMR_EP_FRAMES; f++) {
            nib[f] = (uint8_t)((d[f][48] << 3) | (d[f][47] << 2) | (d[f][46] << 1) | d[f][45]);
        }
        CHECK(dmr_ep_iv_extract_nibbles(nib, 1, &iv) && iv == 0x7E57AB1E);
        nib[4] ^= 0x1; // one error in a word: the receiver's setting reads it
        CHECK(dmr_ep_iv_extract_nibbles(nib, 1, &iv) && iv == 0x7E57AB1E);
        nib[4] ^= 0x4; // two errors in a word: not with 1, with 2 or 3
        CHECK(!dmr_ep_iv_extract_nibbles(nib, 1, &iv));
        CHECK(dmr_ep_iv_extract_nibbles(nib, 2, &iv) && iv == 0x7E57AB1E);
        CHECK(dmr_ep_iv_extract_nibbles(nib, 3, &iv) && iv == 0x7E57AB1E);
    }

    // the PI header
    {
        uint8_t pi[10];
        dmr_ep_pi_t in = {DMR_EP_ARC4, 0x07, 0xDEADBEEF, 0x123456}, out;

        dmr_ep_pi_build(&in, pi);
        CHECK(hexcmp(pi, "211007DEADBEEF123456") == 0);
        CHECK(dmr_ep_pi_parse(pi, &out) && out.alg == DMR_EP_ARC4 && out.key_id == 7 && out.mi == 0xDEADBEEF && out.dst == 0x123456);

        in.alg = DMR_EP_ARC4_HYTERA;
        in.mi = 0x1122334455ULL;
        dmr_ep_pi_build(&in, pi);
        CHECK(pi[0] == 0x02 && pi[1] == 0x68 && pi[2] == 0x07 && hexcmp(pi + 3, "1122334455") == 0);
        CHECK(dmr_ep_pi_parse(pi, &out) && out.alg == DMR_EP_ARC4_HYTERA && out.mi == 0x1122334455ULL);
        pi[9] ^= 1; // a Hytera checksum that is wrong
        CHECK(!dmr_ep_pi_parse(pi, &out));
        pi[0] = 0x55; // not ours
        CHECK(!dmr_ep_pi_parse(pi, &out));
    }

    printf(fails ? "dmr_ep: %d FAILED\n" : "dmr_ep: all passed\n", fails);
    return fails ? 1 : 0;
}
