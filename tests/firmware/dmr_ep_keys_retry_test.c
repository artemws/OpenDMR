// dmr_ep_glue.c, loading the keys from a fresh start: a read that fails (the flash busy with another task) is tried
// again at the next use, and keys read once are not taken away by a later read that fails
#include <stdio.h>
#include <string.h>

#include "custom_data.h"
#include "dmr_ep.h"
#include "dmr_ep_glue.h"
#include "vocoder.h"

static int fails;

#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

bool vocoderMapFrameBits(uint8_t *f, void (*fn)(void *ctx, uint8_t d49[49]), void *ctx)
{
    (void)f;
    (void)fn;
    (void)ctx;
    return false;
}

static int reads, fail_reads;
static uint8_t block[DMR_EP_KEYS_BLOCK_LENGTH];

bool custom_data_read(uint32_t type, uint8_t *data, uint32_t length)
{
    reads++;
    if (fail_reads > 0) {
        fail_reads--;
        return false;
    }
    if (type != CUSTOM_DATA_TYPE_DMR_KEYS || length != sizeof(block)) {
        return false;
    }
    memcpy(data, block, length);
    return true;
}

int main(void)
{
    uint8_t alg, id, key[5];

    block[0] = 1;
    block[4] = DMR_EP_ARC4; // slot 0: id 7, key 11 22 33 44 55
    block[5] = 7;
    memcpy(block + 6, "\x11\x22\x33\x44\x55", 5);

    fail_reads = 2;
    CHECK(!dmrEpKeyForSlot(0, &alg, &id, key)); // the flash fails: no key now ...
    CHECK(!dmrEpKeyForSlot(0, &alg, &id, key)); // ... and again ...
    CHECK(dmrEpKeyForSlot(0, &alg, &id, key) && alg == DMR_EP_ARC4 && id == 7 && key[0] == 0x11); // ... the third is read
    CHECK(reads == 3);
    CHECK(dmrEpKeyForSlot(0, &alg, &id, key) && reads == 3); // read once: not again

    fail_reads = 5; // a later load that fails takes nothing away
    CHECK(!dmrEpKeysLoad());
    CHECK(dmrEpKeyForSlot(0, &alg, &id, key) && id == 7);
    CHECK(dmrEpStats()->keys_read_ok == 1 && dmrEpStats()->keys_read_failed == 3);

    printf(fails ? "dmr_ep_keys_retry: %d FAILED\n" : "dmr_ep_keys_retry: all passed\n", fails);
    return fails ? 1 : 0;
}
