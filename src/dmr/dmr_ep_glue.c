// DMR Enhanced Privacy, the receiver's state: see dmr_ep_glue.h
#include <string.h>

#include "custom_data.h"
#include "dmr_ep_glue.h"
#include "dmr_ep.h"
#include "vocoder.h"

#define LC_FID_MOTOROLA   0x10
#define LC_SO_PRIVACY     0x40
#define FLCO_GROUP        0x00
#define FLCO_UNIT_TO_UNIT 0x03
#define DMR_AMBE_BYTES_EP 9 // one AMBE frame as on air (dmr_l2.h DMR_AMBE_BYTES)

typedef struct {
    bool used;
    uint8_t alg, key_id;
    uint8_t key[DMR_EP_KEY_BYTES];
} ep_key_t;

static ep_key_t keys[DMR_EP_KEY_SLOTS];
static volatile bool keys_loaded; // the codeplug's block was read, or could not be three times in a row
static uint8_t keys_failed;       // reads that failed so far
static bool keys_configured; // and there was one

static volatile bool rx_encrypted;   // the call is encrypted (the LC or a PI header said so)
static volatile bool rx_pi_pending;  // a PI header came (the interrupt), the foreground has not used it yet
static dmr_ep_pi_t rx_pi;            // ... which
static bool rx_ready;                // the cipher is set up for this call: key found, MI known
static uint8_t rx_alg, rx_key_id;
static uint64_t rx_first_mi;         // the MI the call began with (a PI header sent again is not a new call)
static uint8_t rx_last_seq;          // the last burst number decrypted, 0: none yet
static dmr_ep_t rx_ep;
static uint8_t rx_key[DMR_EP_KEY_BYTES]; // the key in use (the voice's IV can set the cipher again)

// The IV is in the voice: the last 4 bits of each of a superframe's 18 frames, as received (before the decryption)
static uint8_t rx_nib[DMR_EP_FRAMES];
static uint32_t rx_nib_seen;             // bit f: frame f's nibble is in
static bool rx_iv_prev_valid;            // the superframe before had its IV read ...
static uint32_t rx_iv_prev;              // ... and it was this
static bool rx_field_valid;              // burst F's field of this call (the algorithm and key id) read
static uint8_t rx_field_alg, rx_field_key_id;

static dmr_ep_stats_t stats;

// The table is filled aside and copied in whole: a task reading the keys while another loads them never sees it half done
bool dmrEpKeysFromBlock(const uint8_t *block, uint32_t length)
{
    ep_key_t tmp[DMR_EP_KEY_SLOTS];
    bool ok = (length == DMR_EP_KEYS_BLOCK_LENGTH) && (block[0] == 1);

    memset(tmp, 0, sizeof(tmp));
    if (ok) {
        for (unsigned i = 0; i < DMR_EP_KEY_SLOTS; i++) {
            const uint8_t *r = block + 4 + (16 * i);

            if (r[0] != DMR_EP_ARC4 && r[0] != DMR_EP_ARC4_HYTERA) {
                continue;
            }
            tmp[i].used = true;
            tmp[i].alg = r[0];
            tmp[i].key_id = r[1];
            memcpy(tmp[i].key, r + 2, DMR_EP_KEY_BYTES);
        }
    }
    memcpy(keys, tmp, sizeof(keys));
    keys_configured = ok;
    return ok;
}

// A block that is there and no good clears the keys; one that cannot be read (absent, or the flash busy with another task:
// the two look the same) leaves them as they are, so that a read that failed once does not take the keys away
bool dmrEpKeysLoad(void)
{
    uint8_t block[DMR_EP_KEYS_BLOCK_LENGTH];

    if (!custom_data_read(CUSTOM_DATA_TYPE_DMR_KEYS, block, sizeof(block))) {
        stats.keys_read_failed++;
        return false;
    }
    stats.keys_read_ok++;
    rx_ready = false;
    return dmrEpKeysFromBlock(block, sizeof(block));
}

// The block is read where the keys are first used (the transmitter, the receiver, the cable), until it has been read; a
// radio whose codeplug has none (or whose flash could not be read three times in a row) stops trying
static void ensure_loaded(void)
{
    if (keys_loaded) {
        return;
    }
    if (dmrEpKeysLoad()) {
        keys_loaded = true;
    } else if (++keys_failed >= 3) {
        keys_loaded = true;
    }
}

bool dmrEpKeysConfigured(void)
{
    ensure_loaded();
    return keys_configured;
}

bool dmrEpKeyForSlot(unsigned slot, uint8_t *alg, uint8_t *key_id, uint8_t key[5])
{
    ensure_loaded();
    if (slot >= DMR_EP_KEY_SLOTS || !keys[slot].used) {
        return false;
    }
    *alg = keys[slot].alg;
    *key_id = keys[slot].key_id;
    memcpy(key, keys[slot].key, DMR_EP_KEY_BYTES);
    return true;
}

bool dmrEpKeySet(uint8_t alg, uint8_t key_id, const uint8_t key[5])
{
    ep_key_t *free_slot = NULL;

    ensure_loaded();
    if (alg != DMR_EP_ARC4 && alg != DMR_EP_ARC4_HYTERA) {
        return false;
    }
    for (int i = 0; i < DMR_EP_KEY_SLOTS; i++) {
        if (keys[i].used && keys[i].alg == alg && keys[i].key_id == key_id) {
            memcpy(keys[i].key, key, DMR_EP_KEY_BYTES);
            return true;
        }
        if (!keys[i].used && free_slot == NULL) {
            free_slot = &keys[i];
        }
    }
    if (free_slot == NULL) {
        return false;
    }
    free_slot->used = true;
    free_slot->alg = alg;
    free_slot->key_id = key_id;
    memcpy(free_slot->key, key, DMR_EP_KEY_BYTES);
    return true;
}

void dmrEpKeyClearAll(void)
{
    keys_loaded = true; // cleared on purpose: the codeplug's are not read behind it
    memset(keys, 0, sizeof(keys));
    rx_ready = false;
}

static const ep_key_t *find_key(uint8_t alg, uint8_t key_id);

void dmrEpRxReset(void)
{
    rx_nib_seen = 0;
    rx_iv_prev_valid = false;
    rx_field_valid = false;
    rx_encrypted = false;
    rx_pi_pending = false;
    rx_ready = false;
    rx_last_seq = 0;
}

void dmrEpRxLc(const uint8_t *lc)
{
    stats.lc_count++;
    stats.lc_last[0] = lc[0];
    stats.lc_last[1] = lc[1];
    stats.lc_last[2] = lc[2];
    if ((lc[0] == FLCO_GROUP || lc[0] == FLCO_UNIT_TO_UNIT) && lc[1] == LC_FID_MOTOROLA && (lc[2] & LC_SO_PRIVACY)) {
        if (!rx_encrypted) {
            stats.encrypted_calls++;
        }
        rx_encrypted = true;
    }
}

void dmrEpRxPiHeader(const uint8_t *pi10)
{
    uint8_t pi[10];
    dmr_ep_pi_t p;

    for (int i = 0; i < 10; i++) { // MODEM_RX_RAM: byte by byte
        pi[i] = pi10[i];
    }
    memcpy(stats.pi_last, pi, 10);
    stats.pi_count++;
    rx_encrypted = true; // a PI header, whatever it holds, is an encrypted call
    if (!dmr_ep_pi_parse(pi, &p)) {
        return; // not an Enhanced Privacy we do: encrypted, never ready, the burst muted
    }
    stats.pi_ours++;
    rx_pi = p;
    // Apply the key/MI immediately so ready is true before the first voice burst
    // (previously deferred to dmrEpRxBurst via rx_pi_pending; if voice was filtered
    // out, ready stayed 0 and everything was muted).
    if (!(rx_ready && p.alg == rx_alg && p.key_id == rx_key_id && p.mi == rx_first_mi)) {
        const ep_key_t *k = find_key(p.alg, p.key_id);

        rx_ready = false;
        if (k != NULL) {
            memcpy(rx_key, k->key, DMR_EP_KEY_BYTES);
            dmr_ep_init(&rx_ep, p.alg, rx_key, p.mi);
            rx_alg = p.alg;
            rx_key_id = p.key_id;
            rx_first_mi = p.mi;
            rx_last_seq = 0;
            rx_ready = true;
            stats.ready_calls++;
        } else {
            stats.pi_no_key++;
        }
    }
    rx_pi_pending = false; // already applied
}

bool dmrEpRxIsEncrypted(void)
{
    return rx_encrypted;
}

static const ep_key_t *find_key(uint8_t alg, uint8_t key_id)
{
    ensure_loaded();
    for (int i = 0; i < DMR_EP_KEY_SLOTS; i++) {
        if (keys[i].used && keys[i].alg == alg && keys[i].key_id == key_id) {
            return &keys[i];
        }
    }
    return NULL;
}

typedef struct {
    const dmr_ep_t *ep; // NULL: only the nibble is read
    unsigned frame;
    uint8_t *nib;       // the IV's nibble of this frame, as received
} xor_ctx_t;

static void xor_frame(void *ctx, uint8_t d49[49])
{
    const xor_ctx_t *x = ctx;

    *x->nib = (uint8_t)(((d49[48] & 1u) << 3) | ((d49[47] & 1u) << 2) | ((d49[46] & 1u) << 1) | (d49[45] & 1u));
    if (x->ep != NULL) {
        dmr_ep_xor_frame(x->ep, x->frame, d49);
    }
}

void dmrEpRxField(const uint8_t frag[4])
{
    uint32_t f = ((uint32_t)frag[0] << 24) | ((uint32_t)frag[1] << 16) | ((uint32_t)frag[2] << 8) | frag[3];
    uint8_t alg, id;

    if (!rx_encrypted) {
        return; // a clear call's burst F is an LC fragment or a reverse channel: not read here
    }
    if (dmr_ep_burst_f_decode(f, &alg, &id)) {
        rx_field_alg = alg;
        rx_field_key_id = id;
        rx_field_valid = true;
        stats.field_ok++;
    } else {
        stats.field_bad++;
    }
}

// After burst F: this superframe's IV is the next one's MI. It confirms ours, sets it again when two in a row say it has
// strayed (a burst F lost with the next A, a PI header that gave an old MI), and lets a call whose PI header was missed
// in (a late entry: the key by burst F's field, the MI from two IVs that follow each other: a random IV passes the CRC
// of 4 bits one time in 16 and the Golay words some of the time, so one alone is not believed)
static void superframe_end(void)
{
    uint32_t iv;
    bool full = (rx_nib_seen == ((1u << DMR_EP_FRAMES) - 1u));

    rx_nib_seen = 0;
    if (!full) {
        return;
    }
    if (!dmr_ep_iv_extract_nibbles(rx_nib, &iv)) {
        stats.iv_bad++;
        rx_iv_prev_valid = false;
        return;
    }
    stats.iv_ok++;
    {
        bool consecutive = rx_iv_prev_valid && (iv == dmr_ep_mi_next_arc4(rx_iv_prev));

        if (rx_ready && rx_alg == DMR_EP_ARC4) {
            if (iv == (uint32_t)rx_ep.mi) {
                stats.iv_match++;
            } else if (consecutive) {
                dmr_ep_init(&rx_ep, DMR_EP_ARC4, rx_key, iv);
                stats.iv_resync++;
            } else if (rx_field_valid && rx_field_alg == 1u && rx_field_key_id == rx_key_id) {
                // Single-IV resync when burst-F field still names our key (lost
                // frames often break the "two consecutive IVs" rule and left
                // match<<ok with resync=0 and muted audio after the first SF).
                dmr_ep_init(&rx_ep, DMR_EP_ARC4, rx_key, iv);
                stats.iv_resync++;
            }
        } else if (!rx_ready && consecutive && rx_field_valid && rx_field_alg == 1u) {
            const ep_key_t *k = find_key(DMR_EP_ARC4, rx_field_key_id);

            if (k != NULL) {
                memcpy(rx_key, k->key, DMR_EP_KEY_BYTES);
                dmr_ep_init(&rx_ep, DMR_EP_ARC4, rx_key, iv);
                rx_alg = DMR_EP_ARC4;
                rx_key_id = rx_field_key_id;
                rx_first_mi = iv;
                rx_last_seq = 6; // at the end of a superframe: the next burst is A
                rx_ready = true;
                stats.ready_calls++;
                stats.late_entries++;
            } else {
                stats.pi_no_key++;
            }
        }
    }
    rx_iv_prev = iv;
    rx_iv_prev_valid = true;
}

// Frame i of burst seq: its nibble kept, and decrypted when `ep` is given
static bool map_frame(uint8_t *frame9, const dmr_ep_t *ep, unsigned seq, unsigned i)
{
    unsigned f = (3u * (seq - 1u)) + i;
    xor_ctx_t ctx = {ep, f, &rx_nib[f]};

    if (ep == NULL) { // only reading: the frame itself is left as it came
        uint8_t copy[DMR_AMBE_BYTES_EP];

        memcpy(copy, frame9, sizeof(copy));
        if (!vocoderMapFrameBits(copy, xor_frame, &ctx)) {
            return false;
        }
    } else if (!vocoderMapFrameBits(frame9, xor_frame, &ctx)) {
        return false;
    }
    rx_nib_seen |= 1u << f;
    return true;
}

bool dmrEpRxBurst(uint8_t burst[27], uint8_t seq)
{
    if (!rx_encrypted) {
        return true; // a clear call: as it is
    }
    if (rx_pi_pending) {
        dmr_ep_pi_t p = rx_pi;

        rx_pi_pending = false;
        if (!(rx_ready && p.alg == rx_alg && p.key_id == rx_key_id && p.mi == rx_first_mi)) { // not the same one again
            const ep_key_t *k = find_key(p.alg, p.key_id);

            rx_ready = false;
            if (k != NULL) {
                memcpy(rx_key, k->key, DMR_EP_KEY_BYTES);
                dmr_ep_init(&rx_ep, p.alg, rx_key, p.mi);
                rx_alg = p.alg;
                rx_key_id = p.key_id;
                rx_first_mi = p.mi;
                rx_last_seq = 0;
                rx_ready = true;
                stats.ready_calls++;
            } else {
                stats.pi_no_key++;
            }
        }
    }
    if (seq < 1 || seq > 6) {
        stats.bursts_muted++;
        return false;
    }
    if (seq == 1) {
        rx_nib_seen = 0; // a superframe begins
    }
    if (!rx_ready) {
        // No cipher yet: the IV and the field of the voice may still let the call in (a late entry); this burst is silence
        for (unsigned i = 0; i < 3; i++) {
            if (!map_frame(burst + (DMR_AMBE_BYTES_EP * i), NULL, seq, i)) {
                break;
            }
        }
        if (seq == 6) {
            superframe_end();
        }
        stats.bursts_muted++;
        return false;
    }
    // The next superframe starts at A (seq 1). Do not treat a repeated or out-of-order
    // burst number as a superframe boundary: doing so advances the ARC4 MI and corrupts
    // every following burst. If F (seq 6) was lost, seq 1 still advances the MI here.
    if (seq == 1 && rx_last_seq > 1 && rx_last_seq < 6) {
        dmr_ep_next_superframe(&rx_ep);
    }
    for (unsigned i = 0; i < 3; i++) {
        if (!map_frame(burst + (DMR_AMBE_BYTES_EP * i), &rx_ep, seq, i)) {
            stats.bursts_muted++;
            return false;
        }
    }
    rx_last_seq = seq;
    if (seq == 6) {
        dmr_ep_next_superframe(&rx_ep);
        superframe_end();
    }
    stats.bursts_decrypted++;
    return true;
}

const volatile dmr_ep_stats_t *dmrEpStats(void)
{
    return &stats;
}

void dmrEpStatsClear(void)
{
    memset((void *)&stats, 0, sizeof(stats));
}

void dmrEpNoteTx(int slot, bool encrypted)
{
    if (encrypted) {
        stats.tx_encrypted++;
    } else if (slot < 0) {
        stats.tx_clear_no_slot++;
    } else {
        stats.tx_clear_no_key++;
    }
    stats.tx_last_slot = (int8_t)slot;
}

void dmrEpNoteRx(bool is_data, uint8_t data_type, bool crc_ok, bool emb_pi)
{
    stats.rx_ints++;
    if (emb_pi) {
        stats.rx_emb_pi++;
    }
    if (!is_data) {
        stats.rx_voice++;
        return;
    }
    if (data_type < 16) {
        if (crc_ok) {
            stats.data_ok[data_type]++;
        } else {
            stats.data_bad[data_type]++;
        }
    }
}

void dmrEpCallInfo(bool *encrypted, bool *ready, uint8_t *alg, uint8_t *key_id, uint32_t *mi)
{
    *encrypted = rx_encrypted;
    *ready = rx_ready;
    *alg = rx_alg;
    *key_id = rx_key_id;
    *mi = (uint32_t)rx_first_mi;
}
