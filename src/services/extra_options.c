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
 * OpenDMR, service: our options (extra_options.h), in a block of ours in the settings' sector, after the PIN block
 * (security.c, 0x6100): not in the OpenGD77 settings, whose bits its CPS has its own meanings for, and not in its
 * custom data, which some codeplugs have no header for. A CPS sector write keeps it. Blank: the defaults (all 0,
 * plus the APRS-over-DMR gateway ID). The last three bytes hold that 24 bit ID, big endian.
 */

#include <string.h>
#include "flash.h"
#include "extra_options.h"
#include "dmr_sms.h"

#define ADDRESS 0x6140
#define MAGIC   0x3154504F // "OPT1"
// Where the APRS "Send via" was until 0.10.3: bits 1..2, the 2nd one shared with EXTRA_OPTION_HIDE_RECENT_CALLERS
#define OLD_APRS_VIA_MASK (3UL << 1)
#define SAT_ELEVATION_DEFAULT 20 // degrees: a pass lower than this is hard to work

typedef extra_options_block_t block_t;
_Static_assert(sizeof(block_t) == 16, "aprs_via is the padding byte of before: the block keeps its size");

static block_t block;

static uint32_t gateway_decode(void)
{
    return ((uint32_t)block.aprs_gateway[0] << 16) | ((uint32_t)block.aprs_gateway[1] << 8) |
           (uint32_t)block.aprs_gateway[2];
}

void extra_options_load(void)
{
    if (!flash_read(ADDRESS, (uint8_t *)&block, sizeof(block)) || (block.magic != MAGIC)) {
        memset(&block, 0xFF, sizeof(block));
        block.magic = MAGIC;
        block.bits = 0;
        block.aprs_gateway[0] = (uint8_t)(APRS_DMR_GATEWAY_DEFAULT >> 16);
        block.aprs_gateway[1] = (uint8_t)(APRS_DMR_GATEWAY_DEFAULT >> 8);
        block.aprs_gateway[2] = (uint8_t)APRS_DMR_GATEWAY_DEFAULT;
        block.aprs_via = APRS_VIA_AFSK;
    } else if (block.aprs_via > APRS_VIA_ALL) {
        // A block before aprs_via: the value as read until 0.10.3, from bits 1..2. The bits stay as they are, so the
        // recent callers (bit 2) are shown or hidden as before; from now on the two are apart.
        uint8_t via = (uint8_t)((block.bits & OLD_APRS_VIA_MASK) >> 1);

        block.aprs_via = (via <= APRS_VIA_BOTH) ? via : APRS_VIA_AFSK;
        (void)flash_write(ADDRESS, (const uint8_t *)&block, sizeof(block));
    }
}

bool extra_option(uint32_t bit)
{
    return (block.bits & bit) != 0;
}

void extra_option_set(uint32_t bit, bool on)
{
    uint32_t bits = on ? (block.bits | bit) : (block.bits & ~bit);

    if (bits != block.bits) {
        block.bits = bits;
        (void)flash_write(ADDRESS, (const uint8_t *)&block, sizeof(block));
    }
}

int extra_options_scan_threshold(void)
{
    return -(int)((block.bits & EXTRA_OPTIONS_SCAN_THRESHOLD_MASK) >> EXTRA_OPTIONS_SCAN_THRESHOLD_SHIFT);
}

void extra_options_set_scan_threshold(int dbm)
{
    uint32_t value = ((dbm < 0) && (dbm > -256)) ? (uint32_t)(-dbm) : 0;
    uint32_t bits = (block.bits & ~EXTRA_OPTIONS_SCAN_THRESHOLD_MASK) | (value << EXTRA_OPTIONS_SCAN_THRESHOLD_SHIFT);

    if (bits != block.bits) {
        block.bits = bits;
        (void)flash_write(ADDRESS, (const uint8_t *)&block, sizeof(block));
    }
}

uint8_t extra_options_qr_map(void)
{
    uint32_t map = (block.bits & EXTRA_OPTIONS_QR_MAP_MASK) >> EXTRA_OPTIONS_QR_MAP_SHIFT;

    return (map < QR_MAPS) ? (uint8_t)map : QR_MAP_GEO;
}

void extra_options_set_qr_map(uint8_t map)
{
    uint32_t bits = (block.bits & ~EXTRA_OPTIONS_QR_MAP_MASK) |
                    ((uint32_t)((map < QR_MAPS) ? map : QR_MAP_GEO) << EXTRA_OPTIONS_QR_MAP_SHIFT);

    if (bits != block.bits) {
        block.bits = bits;
        (void)flash_write(ADDRESS, (const uint8_t *)&block, sizeof(block));
    }
}

uint8_t extra_options_sat_elevation(void)
{
    uint8_t stored = block.sat_elevation; // degrees + 1

    return ((stored == 0) || (stored > EXTRA_OPTIONS_SAT_ELEVATION_MAX + 1)) ? SAT_ELEVATION_DEFAULT
                                                                             : (uint8_t)(stored - 1);
}

void extra_options_set_sat_elevation(uint8_t degrees)
{
    if ((degrees <= EXTRA_OPTIONS_SAT_ELEVATION_MAX) && ((degrees + 1) != block.sat_elevation)) {
        block.sat_elevation = (uint8_t)(degrees + 1);
        (void)flash_write(ADDRESS, (const uint8_t *)&block, sizeof(block));
    }
}

static const uint16_t P25_HANG_MS[EXTRA_OPTIONS_P25_HANGS] = {400, 1000, 2000, 3000, 5000, 10000};

uint8_t extra_options_p25_hang(void)
{
    uint8_t stored = block.p25_hang; // step + 1

    return ((stored == 0) || (stored > EXTRA_OPTIONS_P25_HANGS)) ? 0 : (uint8_t)(stored - 1);
}

void extra_options_set_p25_hang(uint8_t step)
{
    if ((step < EXTRA_OPTIONS_P25_HANGS) && ((step + 1) != block.p25_hang)) {
        block.p25_hang = (uint8_t)(step + 1);
        (void)flash_write(ADDRESS, (const uint8_t *)&block, sizeof(block));
    }
}

uint32_t extra_options_p25_hang_ms(void)
{
    return P25_HANG_MS[extra_options_p25_hang()];
}

uint8_t extra_options_font_size(void)
{
    uint8_t size = (uint8_t)((block.bits & EXTRA_OPTION_FONT_SIZE_MASK) >> EXTRA_OPTION_FONT_SIZE_SHIFT);

    return (size > EXTRA_OPTION_FONT_SIZE_LARGE) ? EXTRA_OPTION_FONT_SIZE_NORMAL : size;
}

void extra_options_set_font_size(uint8_t size)
{
    uint32_t bits;

    if (size > EXTRA_OPTION_FONT_SIZE_LARGE) {
        size = EXTRA_OPTION_FONT_SIZE_LARGE;
    }
    bits = (block.bits & ~EXTRA_OPTION_FONT_SIZE_MASK) | ((uint32_t)size << EXTRA_OPTION_FONT_SIZE_SHIFT);
    if (bits != block.bits) {
        block.bits = bits;
        (void)flash_write(ADDRESS, (const uint8_t *)&block, sizeof(block));
    }
}

void extra_options_get_block(extra_options_block_t *copy)
{
    *copy = block;
}

void extra_options_set_block(const extra_options_block_t *copy)
{
    if (memcmp(copy, &block, sizeof(block)) != 0) {
        block = *copy;
        (void)flash_write(ADDRESS, (const uint8_t *)&block, sizeof(block));
    }
}

uint8_t extra_options_aprs_via(void)
{
    return (block.aprs_via <= APRS_VIA_ALL) ? block.aprs_via : APRS_VIA_AFSK;
}

void extra_options_set_aprs_via(uint8_t via)
{
    if (via > APRS_VIA_ALL) {
        via = APRS_VIA_AFSK;
    }
    if (via != block.aprs_via) {
        block.aprs_via = via;
        (void)flash_write(ADDRESS, (const uint8_t *)&block, sizeof(block));
    }
}

uint8_t extra_options_theme(void)
{
    return block.theme;
}

void extra_options_set_theme(uint8_t theme)
{
    if (theme != block.theme) {
        block.theme = theme;
        (void)flash_write(ADDRESS, (const uint8_t *)&block, sizeof(block));
    }
}

uint8_t extra_options_sms_format(void)
{
    return (block.sms_format < DMR_SMS_FORMATS) ? block.sms_format : DMR_SMS_MOTOROLA;
}

void extra_options_set_sms_format(uint8_t format)
{
    if ((format < DMR_SMS_FORMATS) && (format != block.sms_format)) {
        block.sms_format = format;
        (void)flash_write(ADDRESS, (const uint8_t *)&block, sizeof(block));
    }
}

uint32_t extra_options_aprs_dmr_gateway(void)
{
    uint32_t id = gateway_decode();

    return ((id == 0) || (id == 0xFFFFFFu)) ? APRS_DMR_GATEWAY_DEFAULT : id;
}

void extra_options_set_aprs_dmr_gateway(uint32_t id)
{
    uint8_t gateway[3];

    if ((id == 0) || (id > 0xFFFFFFu)) {
        id = APRS_DMR_GATEWAY_DEFAULT;
    }
    gateway[0] = (uint8_t)(id >> 16);
    gateway[1] = (uint8_t)(id >> 8);
    gateway[2] = (uint8_t)id;
    if (memcmp(gateway, block.aprs_gateway, sizeof(gateway)) != 0) {
        memcpy(block.aprs_gateway, gateway, sizeof(gateway));
        (void)flash_write(ADDRESS, (const uint8_t *)&block, sizeof(block));
    }
}

void extra_options_keep_block(uint32_t sector_address, uint8_t *sector)
{
    if ((ADDRESS >= sector_address) && ((ADDRESS + sizeof(block)) <= (sector_address + FLASH_SECTOR_SIZE))) {
        block_t stored;

        if (flash_read(ADDRESS, (uint8_t *)&stored, sizeof(stored))) {
            memcpy(&sector[ADDRESS - sector_address], &stored, sizeof(stored));
        }
    }
}
