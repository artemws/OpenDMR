// dmr_ep_glue.c, loading the keys from a fresh start in a radio whose codeplug has no key block: it is looked for three
// times (a read can fail by chance) and then no more, the flash is not read at every transmission
#include <stdio.h>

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

static int reads;

bool custom_data_read(uint32_t type, uint8_t *data, uint32_t length)
{
    (void)type;
    (void)data;
    (void)length;
    reads++;
    return false;
}

int main(void)
{
    uint8_t alg, id, key[5];

    for (int i = 0; i < 10; i++) {
        CHECK(!dmrEpKeyForSlot(0, &alg, &id, key));
    }
    CHECK(reads == 3);
    CHECK(!dmrEpKeysConfigured() && reads == 3);

    printf(fails ? "dmr_ep_keys_absent: %d FAILED\n" : "dmr_ep_keys_absent: all passed\n", fails);
    return fails ? 1 : 0;
}
