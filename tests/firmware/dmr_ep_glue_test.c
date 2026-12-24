// src/dmr/dmr_ep_glue.c: the receiver's state (LC, PI header, keys, burst numbers, a lost burst F) with the vocoder's
// frame layer replaced by 49 bits packed in a frame's first 7 bytes
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "codeplug.h"
#include "custom_data.h"
#include "dmr_ep.h"
#include "dmr_ep_glue.h"
#include "vocoder.h"

static int fails;

#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

bool vocoderMapFrameBits(uint8_t *f, void (*fn)(void *ctx, uint8_t d49[49]), void *ctx)
{
    uint8_t d[49];

    for (int i = 0; i < 49; i++) {
        d[i] = (uint8_t)((f[i >> 3] >> (7 - (i & 7))) & 1u);
    }
    fn(ctx, d);
    memset(f, 0, 7);
    for (int i = 0; i < 49; i++) {
        f[i >> 3] |= (uint8_t)(d[i] << (7 - (i & 7)));
    }
    return true;
}


// The codeplug's key block, as the CPS writes it (tools/web/tests/test-ep-keys.mjs makes the same bytes): slot 0 ARC4
// id 1 key 0123456789 "NET1", slot 2 Hytera id 3 key AABBCCDDEE "HYT", the others empty
static const uint8_t block_fixture[DMR_EP_KEYS_BLOCK_LENGTH] = {
    0x01, 0x00, 0x00, 0x00, 0x01, 0x01, 0x01, 0x23, 0x45, 0x67, 0x89, 0x4E, 0x45, 0x54, 0x31, 0x20,
    0x20, 0x20, 0x20, 0x20, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x02, 0x03, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0x48, 0x59, 0x54, 0x20, 0x20,
    0x20, 0x20, 0x20, 0x20, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00
};
static bool block_present = true;
static uint8_t block_bytes[DMR_EP_KEYS_BLOCK_LENGTH];

bool custom_data_read(uint32_t type, uint8_t *data, uint32_t length)
{
    if (!block_present || type != CUSTOM_DATA_TYPE_DMR_KEYS || length != sizeof(block_bytes)) {
        return false;
    }
    memcpy(data, block_bytes, length);
    return true;
}

static uint32_t rng = 777;
static uint32_t rnd(void)
{
    rng = rng * 1664525u + 1013904223u;
    return rng >> 8;
}

typedef struct {
    dmr_ep_t ep;
    uint8_t plain[3][49];
} tx_t;

static bool g_iv = true; // the transmitter puts the next superframe's MI in the voice (ARC4), as the radios do

// burst seq (1..6) of the superframe the transmitter is at: its 3 frames encrypted, packed
static void tx_burst(tx_t *t, unsigned seq, uint8_t out[27])
{
    memset(out, 0, 27);
    for (unsigned i = 0; i < 3; i++) {
        uint8_t d[49];

        for (int b = 0; b < 49; b++) {
            t->plain[i][b] = (uint8_t)(rnd() & 1);
        }
        memcpy(d, t->plain[i], 49);
        dmr_ep_xor_frame(&t->ep, 3 * (seq - 1) + i, d);
        if (g_iv && t->ep.alg == DMR_EP_ARC4) {
            dmr_ep_iv_embed_frame(dmr_ep_mi_next_arc4((uint32_t)t->ep.mi), seq - 1, i, d);
        }
        for (int b = 0; b < 49; b++) {
            out[9 * i + (b >> 3)] |= (uint8_t)(d[b] << (7 - (b & 7)));
        }
    }
}

static bool same_plain(const uint8_t burst[27], const tx_t *t)
{
    for (unsigned i = 0; i < 3; i++) {
        for (int b = 0; b < 45; b++) { // the last 4 bits of a frame are the IV's, not voice
            if (((burst[9 * i + (b >> 3)] >> (7 - (b & 7))) & 1u) != t->plain[i][b]) {
                return false;
            }
        }
    }
    return true;
}

static void send_pi(uint8_t alg, uint8_t key_id, uint64_t mi)
{
    uint8_t pi[10];
    dmr_ep_pi_t p = {alg, key_id, mi, 0x000001};

    dmr_ep_pi_build(&p, pi);
    dmrEpRxPiHeader(pi);
}

static void call(uint8_t alg, const uint8_t key[5], uint64_t mi, int superframes, int lose_f_in)
{
    tx_t t;
    uint8_t burst[27];

    dmr_ep_init(&t.ep, alg, key, mi);
    for (int sf = 0; sf < superframes; sf++) {
        for (unsigned seq = 1; seq <= 6; seq++) {
            tx_burst(&t, seq, burst);
            if (seq == 6) {
                dmr_ep_next_superframe(&t.ep);
                if (sf == lose_f_in) {
                    continue; // burst F not received
                }
            }
            CHECK(dmrEpRxBurst(burst, (uint8_t)seq));
            CHECK(same_plain(burst, &t));
        }
    }
}

int main(void)
{
    const uint8_t key[5] = {0x01, 0x23, 0x45, 0x67, 0x89}, other[5] = {9, 9, 9, 9, 9};
    uint8_t clear[27], copy[27];
    const uint8_t lc_enc[9] = {0x00, 0x10, 0x40, 0, 0, 1, 0, 0x12, 0x34}, lc_clear[9] = {0x00, 0x00, 0x00, 0, 0, 1, 0, 0x12, 0x34};

    for (int i = 0; i < 27; i++) {
        clear[i] = (uint8_t)rnd();
    }

    // a channel's key slot, the bits the CPS writes (test-ep-keys.mjs: slot 3 is 0xB8)
    {
        codeplug_channel_t c;

        memset(&c, 0, sizeof(c));
        c.mode = CODEPLUG_MODE_DMR;
        c.flag3 = 0xB8;
        CHECK(codeplug_channel_ep_slot(&c) == 3);
        c.flag3 = 0xF8;
        CHECK(codeplug_channel_ep_slot(&c) == 7);
        c.flag3 = 0x88;
        CHECK(codeplug_channel_ep_slot(&c) == 0);
        c.flag3 = 0x80; // the tag alone, the bit alone, the bits of the other modes: no key
        CHECK(codeplug_channel_ep_slot(&c) == CODEPLUG_EP_SLOT_NONE);
        c.flag3 = 0x08;
        CHECK(codeplug_channel_ep_slot(&c) == CODEPLUG_EP_SLOT_NONE);
        c.flag3 = 0x07;
        CHECK(codeplug_channel_ep_slot(&c) == CODEPLUG_EP_SLOT_NONE);
        c.flag3 = 0xB8;
        c.mode = CODEPLUG_MODE_P25;
        CHECK(codeplug_channel_ep_slot(&c) == CODEPLUG_EP_SLOT_NONE);
    }

    // the keys of the codeplug: read at the first use
    memcpy(block_bytes, block_fixture, sizeof(block_bytes));
    {
        uint8_t alg, id, k[5];
        const uint8_t k0[5] = {0x01, 0x23, 0x45, 0x67, 0x89}, k2[5] = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE};

        CHECK(dmrEpKeysConfigured());
        CHECK(dmrEpKeyForSlot(0, &alg, &id, k) && alg == DMR_EP_ARC4 && id == 1 && memcmp(k, k0, 5) == 0);
        CHECK(!dmrEpKeyForSlot(1, &alg, &id, k));
        CHECK(dmrEpKeyForSlot(2, &alg, &id, k) && alg == DMR_EP_ARC4_HYTERA && id == 3 && memcmp(k, k2, 5) == 0);
        CHECK(!dmrEpKeyForSlot(8, &alg, &id, k));
        // a call decrypted with the codeplug's keys, none set from the code
        dmrEpRxReset();
        send_pi(DMR_EP_ARC4, 1, 0xCAFEBABE);
        call(DMR_EP_ARC4, k0, 0xCAFEBABE, 3, -1);
        dmrEpRxReset();
        send_pi(DMR_EP_ARC4_HYTERA, 3, 0x0102030405ULL);
        call(DMR_EP_ARC4_HYTERA, k2, 0x0102030405ULL, 2, -1);
        // a block that is no good: no keys, not configured; none at all: the same
        block_bytes[0] = 2;
        CHECK(!dmrEpKeysLoad() && !dmrEpKeysConfigured() && !dmrEpKeyForSlot(0, &alg, &id, k));
        block_present = false;
        CHECK(!dmrEpKeysLoad() && !dmrEpKeysConfigured());
        block_present = true;
        memcpy(block_bytes, block_fixture, sizeof(block_bytes));
        block_bytes[4] = 9; // an algorithm we do not know: that slot is empty
        CHECK(dmrEpKeysLoad() && !dmrEpKeyForSlot(0, &alg, &id, k) && dmrEpKeyForSlot(2, &alg, &id, k));
    }
    memcpy(copy, clear, 27);

    // a clear call: untouched
    dmrEpRxReset();
    dmrEpRxLc(lc_clear);
    CHECK(!dmrEpRxIsEncrypted());
    CHECK(dmrEpRxBurst(copy, 1) && memcmp(copy, clear, 27) == 0);

    // encrypted (the LC says so), no PI header yet or no key: nothing to play
    dmrEpKeyClearAll();
    dmrEpRxReset();
    dmrEpRxLc(lc_enc);
    CHECK(dmrEpRxIsEncrypted());
    CHECK(!dmrEpRxBurst(copy, 1));
    send_pi(DMR_EP_ARC4, 7, 0xDEADBEEF);
    CHECK(!dmrEpRxBurst(copy, 1)); // no key for id 7

    // the key arrives: the next call decrypts, over several superframes
    CHECK(dmrEpKeySet(DMR_EP_ARC4, 7, key));
    dmrEpRxReset();
    dmrEpRxLc(lc_enc);
    send_pi(DMR_EP_ARC4, 7, 0xDEADBEEF);
    call(DMR_EP_ARC4, key, 0xDEADBEEF, 4, -1);

    // a PI header sent again in the middle of the call does not restart the MI
    dmrEpRxReset();
    send_pi(DMR_EP_ARC4, 7, 0x0BADC0DE);
    {
        tx_t t;
        uint8_t b[27];

        dmr_ep_init(&t.ep, DMR_EP_ARC4, key, 0x0BADC0DE);
        for (unsigned seq = 1; seq <= 6; seq++) {
            tx_burst(&t, seq, b);
            CHECK(dmrEpRxBurst(b, (uint8_t)seq) && same_plain(b, &t));
        }
        dmr_ep_next_superframe(&t.ep);
        send_pi(DMR_EP_ARC4, 7, 0x0BADC0DE); // again
        for (unsigned seq = 1; seq <= 6; seq++) {
            tx_burst(&t, seq, b);
            CHECK(dmrEpRxBurst(b, (uint8_t)seq) && same_plain(b, &t));
        }
    }

    // A repeated burst number is not a superframe boundary and must not step the MI.
    dmrEpRxReset();
    send_pi(DMR_EP_ARC4, 7, 0x76543210);
    {
        tx_t t;
        uint8_t b[27];

        dmr_ep_init(&t.ep, DMR_EP_ARC4, key, 0x76543210);
        tx_burst(&t, 1, b);
        CHECK(dmrEpRxBurst(b, 1) && same_plain(b, &t));
        tx_burst(&t, 2, b);
        CHECK(dmrEpRxBurst(b, 2) && same_plain(b, &t));
        tx_burst(&t, 2, b); // duplicate seq 2
        CHECK(dmrEpRxBurst(b, 2) && same_plain(b, &t));
        for (unsigned seq = 3; seq <= 6; seq++) {
            tx_burst(&t, seq, b);
            CHECK(dmrEpRxBurst(b, (uint8_t)seq) && same_plain(b, &t));
        }
        dmr_ep_next_superframe(&t.ep);
        tx_burst(&t, 1, b);
        CHECK(dmrEpRxBurst(b, 1) && same_plain(b, &t));
    }

    // burst F lost in the second superframe: the MI steps all the same
    dmrEpRxReset();
    send_pi(DMR_EP_ARC4, 7, 0x12345678);
    call(DMR_EP_ARC4, key, 0x12345678, 5, 1);

<<<<<<< HEAD
    // the same call back after its tracking was lost (a mid-over end, no terminator seen): the cipher kept, the voice
    // goes on from where it was; another call (another LC): reset, muted until its PI header
    {
        const uint8_t lc_other[9] = {0x00, 0x10, 0x40, 0, 0, 2, 0, 0x12, 0x34}; // as lc_enc, another destination
        const volatile dmr_ep_stats_t *st = dmrEpStats();
        tx_t t;
        uint8_t b[27];

        dmrEpStatsClear();
        dmrEpRxReset();
        dmrEpRxLc(lc_enc);
        send_pi(DMR_EP_ARC4, 7, 0x0DD0C0DE);
        dmr_ep_init(&t.ep, DMR_EP_ARC4, key, 0x0DD0C0DE);
        for (unsigned seq = 1; seq <= 6; seq++) {
            tx_burst(&t, seq, b);
            CHECK(dmrEpRxBurst(b, (uint8_t)seq) && same_plain(b, &t));
        }
        dmr_ep_next_superframe(&t.ep);
        dmrEpRxCall(lc_enc); // call_lc(): the same LC again, as after a lost superframe
        CHECK(st->rejoins == 1 && st->resets == 1);
        for (unsigned seq = 1; seq <= 6; seq++) {
            tx_burst(&t, seq, b);
            CHECK(dmrEpRxBurst(b, (uint8_t)seq) && same_plain(b, &t));
        }
        dmr_ep_next_superframe(&t.ep);
        dmrEpRxCall(lc_other); // another call: a reset
        dmrEpRxLc(lc_other);
        tx_burst(&t, 1, b);
        CHECK(!dmrEpRxBurst(b, 1) && st->resets == 2);
        send_pi(DMR_EP_ARC4, 7, 0x13579BDF); // a new over's PI header: in again
        dmr_ep_init(&t.ep, DMR_EP_ARC4, key, 0x13579BDF);
        tx_burst(&t, 1, b);
        CHECK(dmrEpRxBurst(b, 1) && same_plain(b, &t));
        dmrEpRxCall(lc_clear); // the same identity back, but its LC came clear
        dmrEpRxLc(lc_clear);
        CHECK(!dmrEpRxIsEncrypted());
        memcpy(b, clear, 27);
        CHECK(dmrEpRxBurst(b, 1) && memcmp(b, clear, 27) == 0); // the cipher dropped: as it is
    }

    // the real rejoin: whole superframes of the same call went by unheard (a relock after a mid-over
    // tracking loss) - the cipher kept, but the MI is chain steps behind the air's; the first IV after it
    // is believed on its own, the voice is right from the next superframe on
    {
        const volatile dmr_ep_stats_t *st = dmrEpStats();
        tx_t t;
        uint8_t b[27];

        dmrEpStatsClear();
        dmrEpRxReset();
        dmrEpRxLc(lc_enc);
        send_pi(DMR_EP_ARC4, 7, 0xA11CE5A5);
        dmr_ep_init(&t.ep, DMR_EP_ARC4, key, 0xA11CE5A5);
        for (unsigned seq = 1; seq <= 6; seq++) { // superframe 0 heard
            tx_burst(&t, seq, b);
            CHECK(dmrEpRxBurst(b, (uint8_t)seq) && same_plain(b, &t));
        }
        dmr_ep_next_superframe(&t.ep);
        for (int skip = 0; skip < 3; skip++) { // superframes 1 - 3 lost with the tracking
            for (unsigned seq = 1; seq <= 6; seq++) {
                tx_burst(&t, seq, b);
            }
            dmr_ep_next_superframe(&t.ep);
        }
        dmrEpRxCall(lc_enc); // its LC again, as after a relock
        CHECK(st->rejoins == 1);
        {
            int wrong = -1, right = -1;

            for (int sf = 4; sf < 8; sf++) { // superframes 4 - 7 heard: the first on the MI left over (garbage),
                bool all = true;          // ... then the IV placed it, the voice right from superframe 5 on

                for (unsigned seq = 1; seq <= 6; seq++) {
                    tx_burst(&t, seq, b);
                    CHECK(dmrEpRxBurst(b, (uint8_t)seq));
                    all = all && same_plain(b, &t);
                }
                dmr_ep_next_superframe(&t.ep);
                if (!all && wrong < 0) {
                    wrong = sf;
                }
                if (all && right < 0) {
                    right = sf;
                }
            }
            CHECK(wrong == 4 && right == 5);
            CHECK(st->iv_ok == 5 && st->iv_match == 4 && st->iv_resync == 1);
        }
    }

=======
>>>>>>> parent of 791f14e (ep-fix)
    // another key id, the wrong key, an algorithm we do not do
    dmrEpRxReset();
    send_pi(DMR_EP_ARC4, 8, 0x11111111);
    CHECK(!dmrEpRxBurst(copy, 1));
    CHECK(dmrEpKeySet(DMR_EP_ARC4, 8, other));
    dmrEpRxReset();
    send_pi(DMR_EP_ARC4, 8, 0x11111111);
    {
        tx_t t;
        uint8_t b[27];

        dmr_ep_init(&t.ep, DMR_EP_ARC4, key, 0x11111111); // the transmitter has another key
        tx_burst(&t, 1, b);
        CHECK(dmrEpRxBurst(b, 1) && !same_plain(b, &t));
    }
    dmrEpRxReset();
    {
        uint8_t pi[10] = {0x25, 0x10, 7, 1, 2, 3, 4, 0, 0, 1}; // AES-256 (0x25): not ours

        dmrEpRxPiHeader(pi);
        CHECK(dmrEpRxIsEncrypted() && !dmrEpRxBurst(copy, 1));
    }

    // Hytera
    CHECK(dmrEpKeySet(DMR_EP_ARC4_HYTERA, 3, key));
    dmrEpRxReset();
    send_pi(DMR_EP_ARC4_HYTERA, 3, 0x1122334455ULL);
    call(DMR_EP_ARC4_HYTERA, key, 0x1122334455ULL, 3, -1);

    // a call over: the next one starts clear again
    dmrEpRxReset();
    CHECK(!dmrEpRxIsEncrypted());
    memcpy(copy, clear, 27);
    CHECK(dmrEpRxBurst(copy, 2) && memcmp(copy, clear, 27) == 0);

    // the IV in the voice: confirms the MI, sets it again after a PI header that gave a wrong one, lets a call in without
    // its PI header; and a transmitter without it (older firmware) is not disturbed by random bits that read as one
    {
        const uint8_t k11[5] = {1, 2, 3, 4, 5};
        const volatile dmr_ep_stats_t *st = dmrEpStats();
        uint8_t frag[4];
        uint32_t fld = dmr_ep_burst_f_field(DMR_EP_ARC4, 0x11);
        int first_ok;

        frag[0] = (uint8_t)(fld >> 24);
        frag[1] = (uint8_t)(fld >> 16);
        frag[2] = (uint8_t)(fld >> 8);
        frag[3] = (uint8_t)fld;
        CHECK(dmrEpKeySet(DMR_EP_ARC4, 0x11, k11));

        // every superframe's IV read and equal to the MI we step to
        dmrEpStatsClear();
        dmrEpRxReset();
        dmrEpRxLc(lc_enc);
        send_pi(DMR_EP_ARC4, 0x11, 0x13572468);
        call(DMR_EP_ARC4, k11, 0x13572468, 6, -1);
        CHECK(st->iv_ok == 6 && st->iv_match == 6 && st->iv_resync == 0 && st->iv_bad == 0);

        // the PI header's MI is wrong: the second IV in a row sets it right, the voice is right from the third superframe
        dmrEpStatsClear();
        dmrEpRxReset();
        dmrEpRxLc(lc_enc);
        send_pi(DMR_EP_ARC4, 0x11, 0x0000AAAA); // not the transmitter's
        {
            tx_t t;
            uint8_t b[27];
            int good_from = -1;

            dmr_ep_init(&t.ep, DMR_EP_ARC4, k11, 0x2BCDEF01);
            for (int sf = 0; sf < 6; sf++) {
                bool all = true;

                for (unsigned seq = 1; seq <= 6; seq++) {
                    tx_burst(&t, seq, b);
                    CHECK(dmrEpRxBurst(b, (uint8_t)seq));
                    all = all && same_plain(b, &t);
                }
                dmr_ep_next_superframe(&t.ep);
                if (all && good_from < 0) {
                    good_from = sf;
                }
            }
            CHECK(good_from == 2 && st->iv_resync == 1);
        }

        // no PI header, burst F's field and two IVs in a row: in from the third superframe
        dmrEpStatsClear();
        dmrEpRxReset();
        dmrEpRxLc(lc_enc);
        {
            tx_t t;
            uint8_t b[27];

            first_ok = -1;
            dmr_ep_init(&t.ep, DMR_EP_ARC4, k11, 0x2468ACE0);
            for (int sf = 0; sf < 6; sf++) {
                for (unsigned seq = 1; seq <= 6; seq++) {
                    tx_burst(&t, seq, b);
                    if (seq == 6) {
                        dmrEpRxField(frag);
                    }
                    if (dmrEpRxBurst(b, (uint8_t)seq)) {
                        if (first_ok < 0) {
                            first_ok = sf;
                        }
                        CHECK(same_plain(b, &t));
                    }
                }
                dmr_ep_next_superframe(&t.ep);
            }
            CHECK(first_ok == 2 && st->late_entries == 1 && st->field_ok == 6);
        }

        // ... but not with a key id nobody has
        dmrEpStatsClear();
        dmrEpRxReset();
        dmrEpRxLc(lc_enc);
        {
            tx_t t;
            uint8_t b[27];
            uint32_t other = dmr_ep_burst_f_field(DMR_EP_ARC4, 0x55);
            uint8_t frag2[4] = {(uint8_t)(other >> 24), (uint8_t)(other >> 16), (uint8_t)(other >> 8), (uint8_t)other};
            int played = 0;

            dmr_ep_init(&t.ep, DMR_EP_ARC4, k11, 0x2468ACE0);
            for (int sf = 0; sf < 4; sf++) {
                for (unsigned seq = 1; seq <= 6; seq++) {
                    tx_burst(&t, seq, b);
                    if (seq == 6) {
                        dmrEpRxField(frag2);
                    }
                    played += dmrEpRxBurst(b, (uint8_t)seq) ? 1 : 0;
                }
                dmr_ep_next_superframe(&t.ep);
            }
            CHECK(played == 0 && st->late_entries == 0);
        }

        // a transmitter without the IV: its random bits read as one now and then, never twice in a row
        g_iv = false;
        dmrEpStatsClear();
        dmrEpRxReset();
        dmrEpRxLc(lc_enc);
        send_pi(DMR_EP_ARC4, 0x11, 0x00C0FFEE);
        call(DMR_EP_ARC4, k11, 0x00C0FFEE, 60, -1);
        CHECK(st->iv_resync == 0);
        g_iv = true;
    }

    // stats / NoteRx
    {
        const volatile dmr_ep_stats_t *st = dmrEpStats();
        dmrEpStatsClear();
        dmrEpRxReset();
        send_pi(DMR_EP_ARC4, 77, 1); // no such key
        CHECK(!dmrEpRxBurst(copy, 1) && st->pi_no_key == 1 && st->bursts_muted == 1);
        dmrEpNoteRx(true, 0, true, false);
        dmrEpNoteRx(true, 0, false, true);
        dmrEpNoteRx(true, 1, true, false);
        dmrEpNoteRx(false, 0, true, true);
        CHECK(st->data_ok[0] == 1 && st->data_bad[0] == 1 && st->data_ok[1] == 1);
        CHECK(st->rx_ints == 4 && st->rx_voice == 1 && st->rx_emb_pi == 2);
        dmrEpStatsClear();
        CHECK(st->pi_count == 0 && st->data_ok[0] == 0 && st->bursts_muted == 0);
    }

    printf(fails ? "dmr_ep_glue: %d FAILED\n" : "dmr_ep_glue: all passed\n", fails);
    return fails ? 1 : 0;
}
