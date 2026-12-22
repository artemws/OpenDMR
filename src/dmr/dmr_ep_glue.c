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

typedef struct {
    bool used;
    uint8_t alg, key_id;
    uint8_t key[DMR_EP_KEY_BYTES];
} ep_key_t;

static ep_key_t keys[DMR_EP_KEY_SLOTS];
static bool keys_loaded;     // the codeplug's block was read (or tried)
static bool keys_configured; // and there was one

static volatile bool rx_encrypted;   // the call is encrypted (the LC or a PI header said so)
static volatile bool rx_pi_pending;  // a PI header came (the interrupt), the foreground has not used it yet
static dmr_ep_pi_t rx_pi;            // ... which
static bool rx_ready;                // the cipher is set up for this call: key found, MI known
static uint8_t rx_alg, rx_key_id;
static uint64_t rx_first_mi;         // the MI the call began with (a PI header sent again is not a new call)
static uint8_t rx_last_seq;          // the last burst number decrypted, 0: none yet
static dmr_ep_t rx_ep;

static dmr_ep_stats_t stats;

bool dmrEpKeysFromBlock(const uint8_t *block, uint32_t length)
{
    memset(keys, 0, sizeof(keys));
    keys_configured = false;
    if (length != DMR_EP_KEYS_BLOCK_LENGTH || block[0] != 1) {
        return false;
    }
    keys_configured = true;
    for (unsigned i = 0; i < DMR_EP_KEY_SLOTS; i++) {
        const uint8_t *r = block + 4 + (16 * i);

        if (r[0] != DMR_EP_ARC4 && r[0] != DMR_EP_ARC4_HYTERA) {
            continue;
        }
        keys[i].used = true;
        keys[i].alg = r[0];
        keys[i].key_id = r[1];
        memcpy(keys[i].key, r + 2, DMR_EP_KEY_BYTES);
    }
    return true;
}

bool dmrEpKeysLoad(void)
{
    uint8_t block[DMR_EP_KEYS_BLOCK_LENGTH];

    keys_loaded = true;
    rx_ready = false;
    if (!custom_data_read(CUSTOM_DATA_TYPE_DMR_KEYS, block, sizeof(block))) {
        memset(keys, 0, sizeof(keys));
        keys_configured = false;
        return false;
    }
    return dmrEpKeysFromBlock(block, sizeof(block));
}

// The block is read where the keys are first used, in the task that decrypts (the flash read, once)
static void ensure_loaded(void)
{
    if (!keys_loaded) {
        (void)dmrEpKeysLoad();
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

void dmrEpRxReset(void)
{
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
    rx_pi_pending = true;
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
    const dmr_ep_t *ep;
    unsigned frame;
} xor_ctx_t;

static void xor_frame(void *ctx, uint8_t d49[49])
{
    const xor_ctx_t *x = ctx;

    dmr_ep_xor_frame(x->ep, x->frame, d49);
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
                dmr_ep_init(&rx_ep, p.alg, k->key, p.mi);
                rx_alg = p.alg;
                rx_key_id = p.key_id;
                rx_first_mi = p.mi;
                rx_last_seq = 0;
                rx_ready = true;
            } else {
                stats.pi_no_key++;
            }
        }
    }
    if (!rx_ready || seq < 1 || seq > 6) {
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
        xor_ctx_t ctx = {&rx_ep, 3u * (unsigned)(seq - 1) + i};

        if (!vocoderMapFrameBits(burst + 9 * i, xor_frame, &ctx)) {
            stats.bursts_muted++;
            return false;
        }
    }
    rx_last_seq = seq;
    if (seq == 6) {
        dmr_ep_next_superframe(&rx_ep);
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
