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
 * OpenDMR, service: reading the codeplug. After OpenDM32 user/SOURCE/functions/codeplug.c.
 *
 * Layout (data flash window addresses): the "EEPROM" part from 0 (the GD-77 had an EEPROM there), the "flash" part
 * from FLASH_PART_OFFSET (128 KB on the MD-UV380 platform the DM-32 build uses). Channels 1 - 128 are in the EEPROM
 * part, the others in the flash part in banks of 128, each bank after a 16 byte table of the channels in use.
 */

#include <stddef.h>
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "flash.h"
#include "codeplug.h"
#include "custom_data.h"
#include "power.h"
#include "tones.h"

#define FLASH_PART_OFFSET (128 * 1024)

#define ADDR_USER_CALLSIGN         0x00E0
#define ADDR_USER_DMRID            0x00E8
#define ADDR_LAST_USED             0x6000 // "LUCZ", then a byte a zone; "all channels" as 16 bits (channel - 1)
#define ADDR_CHANNEL_HEADER_EEPROM 0x3780
#define ADDR_CHANNEL_EEPROM        0x3790
#define ADDR_ZONE_IN_USE           0x8010
#define ADDR_ZONE_LIST             0x8030
#define ADDR_ZONE_FORMAT_CHECK     0x8060 // see check_channels_per_zone()
#define ADDR_CHANNEL_HEADER_FLASH  0x7B1B0
#define ADDR_CHANNEL_FLASH         0x7B1C0

#define ADDR_VFO_A 0x7590 // VFO B follows

#define CHANNEL_SIZE      56
#define BANK_HEADER_SIZE  16 // the channels in use of a bank, before it
#define CHANNELS_PER_BANK 128
#define CHANNEL_BANKS     8
#define ZONE_IN_USE_SIZE  32
#define ZONE_SIZE_16      48  // 16 channels a zone
#define ZONE_SIZE_80      176 // 80 channels a zone
#define ZONES_MAX         68
#define LAST_USED_SIZE    (ZONES_MAX + 2)
#define SQUELCH_MAX       21
#define SQUELCH_DEFAULT   10

#define VFO_DEFAULT_FREQUENCY 14400000 // 144 MHz, DEFAULT_USER_FREQUENCY_BANDS[RADIO_BAND_VHF].minFreq
#define VFO_STEP_MASK         0xF0     // vfo_flag5: the step index in the high nibble

_Static_assert(offsetof(codeplug_channel_t, not_in_codeplug_flag) == CHANNEL_SIZE,
               "a channel is 56 bytes in the codeplug");

static uint8_t zones_in_use[ZONE_IN_USE_SIZE];
static uint8_t channels_in_use[(CHANNEL_BANKS * CHANNELS_PER_BANK) / 8];
static int channels_per_zone = 16;
static int channel_total;
static uint8_t last_used[LAST_USED_SIZE];
static bool last_used_changed;

static void power_off_save(void);
static void last_used_save(void);

uint32_t codeplug_bcd_to_int(uint32_t bcd)
{
    uint32_t result = 0;
    uint32_t multiplier = 1;

    while (bcd) {
        result += (bcd & 0x0F) * multiplier;
        multiplier *= 10;
        bcd >>= 4;
    }
    return result;
}

static uint32_t swap32(uint32_t n)
{
    return ((n & 0xFF) << 24) | ((n & 0xFF00) << 8) | ((n >> 8) & 0xFF00) | (n >> 24);
}

void codeplug_name_to_string(const char *name, char *out, int length)
{
    int i;

    for (i = 0; (i < length) && (name[i] != (char)0xFF) && (name[i] != 0); i++) {
        out[i] = name[i];
    }
    out[i] = 0;
}

// Zone format: at 0x806F is the last byte of the second zone's name with 16 channels a zone (0xFF filled by the CPS),
// or the high byte of a channel number with 80 channels a zone (0 - 4, as there are at most 1024 channels)
static void check_channels_per_zone(void)
{
    uint8_t buffer[16];

    if (flash_read(ADDR_ZONE_FORMAT_CHECK, buffer, sizeof(buffer)) && (buffer[15] <= 0x04)) {
        channels_per_zone = 80;
    }
}

static uint32_t channel_address(int number);

static bool all_ones(const uint8_t *data, unsigned size)
{
    for (unsigned i = 0; i < size; i++) {
        if (data[i] != 0xFF) {
            return false;
        }
    }
    return true;
}

// The 56 stored bytes of a channel that was never written: no real channel reads like that
static bool channel_erased(int number)
{
    uint8_t stored[CHANNEL_SIZE];

    return flash_read(channel_address(number), stored, sizeof(stored)) && all_ones(stored, sizeof(stored));
}

static uint32_t bank_header_address(int bank)
{
    if (bank == 0) {
        return ADDR_CHANNEL_HEADER_EEPROM;
    }
    return FLASH_PART_OFFSET + ADDR_CHANNEL_HEADER_FLASH +
           ((bank - 1) * ((CHANNELS_PER_BANK * CHANNEL_SIZE) + BANK_HEADER_SIZE));
}

void codeplug_init(void)
{
    flash_read(ADDR_ZONE_IN_USE, zones_in_use, sizeof(zones_in_use));
    for (int bank = 0; bank < CHANNEL_BANKS; bank++) {
        flash_read(bank_header_address(bank), &channels_in_use[bank * 16], 16);
    }
    // A window that was never written reads as all ones: 256 zones (ZONES_MAX is 68) and every channel in use. A
    // zone bitmap of all ones cannot be a real one; a bank's can (its 128 channels all in use), so a channel of
    // such a bank is kept only when its stored record is not erased as well.
    if (all_ones(zones_in_use, sizeof(zones_in_use))) {
        memset(zones_in_use, 0, sizeof(zones_in_use));
    }
    for (int bank = 0; bank < CHANNEL_BANKS; bank++) {
        uint8_t *header = &channels_in_use[bank * (CHANNELS_PER_BANK / 8)];

        if (!all_ones(header, CHANNELS_PER_BANK / 8)) {
            continue;
        }
        for (int i = 0; i < CHANNELS_PER_BANK; i++) {
            if (channel_erased((bank * CHANNELS_PER_BANK) + i + 1)) {
                header[i / 8] &= (uint8_t)~(1 << (i % 8));
            }
        }
    }
    check_channels_per_zone();

    uint8_t tag[4];

    memset(last_used, 0, sizeof(last_used));
    if (flash_read(ADDR_LAST_USED, tag, sizeof(tag)) && (memcmp(tag, "LUCZ", 4) == 0)) {
        flash_read(ADDR_LAST_USED + 4, last_used, sizeof(last_used));
    }
    last_used_changed = false;
    power_off_save_register(power_off_save);

    channel_total = 0;
    for (unsigned i = 0; i < sizeof(channels_in_use); i++) {
        channel_total += __builtin_popcount(channels_in_use[i]);
    }

    codeplug_contacts_init();
}

void codeplug_get_radio_name(char *out)
{
    char name[8];

    flash_read(ADDR_USER_CALLSIGN, (uint8_t *)name, sizeof(name));
    codeplug_name_to_string(name, out, sizeof(name));
}

uint32_t codeplug_get_dmr_id(void)
{
    uint32_t id = 0;

    flash_read(ADDR_USER_DMRID, (uint8_t *)&id, sizeof(id));
    return codeplug_bcd_to_int(swap32(id));
}

int codeplug_zone_count(void)
{
    int count = 1; // the "all channels" zone

    for (int i = 0; i < ZONE_IN_USE_SIZE; i++) {
        count += __builtin_popcount(zones_in_use[i]);
    }
    return count;
}

bool codeplug_get_zone(int number, codeplug_zone_t *zone)
{
    int found = -1;
    int count = -1;

    memset(zone, 0, sizeof(*zone));

    if (number == (codeplug_zone_count() - 1)) {
        strncpy(zone->name, "All channels", sizeof(zone->name));
        zone->channel_count = channel_total;
        zone->index = -1;
        return true;
    }

    // The zone list may have holes: the number-th zone in use
    for (int i = 0; (i < (ZONE_IN_USE_SIZE * 8)) && (found < 0); i++) {
        if ((zones_in_use[i / 8] >> (i % 8)) & 1) {
            if (++count == number) {
                found = i;
            }
        }
    }
    if (found < 0) {
        zone->index = -2;
        return false;
    }

    zone->index = found;
    flash_read(ADDR_ZONE_LIST + (found * (16 + (2 * channels_per_zone))), (uint8_t *)zone,
               ((channels_per_zone == 16) ? ZONE_SIZE_16 : ZONE_SIZE_80));
    for (int i = channels_per_zone; i < CODEPLUG_ZONE_CHANNELS; i++) {
        zone->channels[i] = 0;
    }
    while ((zone->channel_count < channels_per_zone) && (zone->channels[zone->channel_count] != 0)) {
        zone->channel_count++;
    }
    return true;
}

// Only the bytes the CPS reads: the name and the fixed number of channel slots. channel_count and index are ours in
// RAM (codeplug_get_zone()), never in the codeplug. Write the whole record of the detected format: 48 or 176 bytes.
static bool zone_write(const codeplug_zone_t *zone)
{
    static uint8_t data[ZONE_SIZE_80]; // not on the UI task stack
    int size = CODEPLUG_NAME_LENGTH + (2 * channels_per_zone);

    if ((zone->index < 0) || (zone->index >= ZONES_MAX) ||
        !((zones_in_use[zone->index / 8] >> (zone->index % 8)) & 1) ||
        (zone->channel_count > channels_per_zone)) {
        return false;
    }
    memcpy(data, zone->name, CODEPLUG_NAME_LENGTH);
    for (int i = 0; i < channels_per_zone; i++) {
        uint16_t number = (i < zone->channel_count) ? zone->channels[i] : 0;

        data[CODEPLUG_NAME_LENGTH + (2 * i)] = (uint8_t)number;
        data[CODEPLUG_NAME_LENGTH + (2 * i) + 1] = (uint8_t)(number >> 8);
    }
    return flash_write(ADDR_ZONE_LIST + ((uint32_t)zone->index * size), data, (uint32_t)size);
}

bool codeplug_add_channel_to_zone(int zone_number, int channel)
{
    static codeplug_zone_t zone; // 176 bytes: not on the UI task stack

    if (!codeplug_get_zone(zone_number, &zone) || (zone.index < 0) || !codeplug_channel_in_use(channel) ||
        (zone.channel_count >= channels_per_zone)) {
        return false;
    }
    for (int i = 0; i < zone.channel_count; i++) {
        if (zone.channels[i] == channel) {
            return false; // already there
        }
    }
    zone.channels[zone.channel_count++] = (uint16_t)channel;
    return zone_write(&zone);
}

// The main firmware reads "all channels" one byte before the table (SAFE_MIN(-1, ...) is -1), over zone 0: here it is
// read where it was meant to be, the last two bytes, and channel 1 is used when that is not a channel in use
int codeplug_get_last_used_channel(int zone_index)
{
    if (zone_index >= 0) {
        return last_used[(zone_index < ZONES_MAX) ? zone_index : (ZONES_MAX - 1)];
    }

    int number = (last_used[ZONES_MAX] | (last_used[ZONES_MAX + 1] << 8)) + 1;

    return codeplug_channel_in_use(number) ? number : CODEPLUG_CHANNELS_MIN;
}

void codeplug_set_last_used_channel(int zone_index, int value)
{
    taskENTER_CRITICAL();
    if (zone_index >= 0) {
        int i = (zone_index < ZONES_MAX) ? zone_index : (ZONES_MAX - 1);

        if ((value >= 0) && (value <= 0xFF) && (last_used[i] != (uint8_t)value)) {
            last_used[i] = (uint8_t)value;
            last_used_changed = true;
        }
    } else if (value >= CODEPLUG_CHANNELS_MIN) {
        uint16_t stored = (uint16_t)(value - 1);

        if ((last_used[ZONES_MAX] != (uint8_t)stored) || (last_used[ZONES_MAX + 1] != (uint8_t)(stored >> 8))) {
            last_used[ZONES_MAX] = (uint8_t)stored;
            last_used[ZONES_MAX + 1] = (uint8_t)(stored >> 8);
            last_used_changed = true;
        }
    }
    taskEXIT_CRITICAL();
}

// At power off (power_off_save_register()): the table with its tag, only when something changed
static void last_used_save(void)
{
    uint8_t data[4 + LAST_USED_SIZE];

    if (!last_used_changed) {
        return;
    }
    memcpy(data, "LUCZ", 4);
    memcpy(&data[4], last_used, sizeof(last_used));
    if (flash_write(ADDR_LAST_USED, data, sizeof(data))) {
        last_used_changed = false;
    }
}

int codeplug_channel_count(void)
{
    return channel_total;
}

bool codeplug_channel_in_use(int number)
{
    if ((number < CODEPLUG_CHANNELS_MIN) || (number > CODEPLUG_CHANNELS_MAX)) {
        return false;
    }
    number--;
    return ((channels_in_use[number / 8] >> (number % 8)) & 1) != 0;
}

static uint32_t int_to_bcd(uint32_t n)
{
    uint32_t result = 0;

    for (int shift = 0; (n > 0) && (shift < 32); shift += 4) {
        result |= (n % 10) << shift;
        n /= 10;
    }
    return result;
}

// codeplugSetUserDMRID()
bool codeplug_set_dmr_id(uint32_t id)
{
    uint32_t stored = swap32(int_to_bcd(id));

    return flash_write(ADDR_USER_DMRID, (const uint8_t *)&stored, sizeof(stored));
}

// CTCSS tones are BCD in the codeplug, DCS codes have flags in the high bits
static uint16_t css_from_codeplug(uint16_t tone)
{
    if ((tone == 0) || (tone == CODEPLUG_CSS_NONE)) {
        return CODEPLUG_CSS_NONE;
    }
    if ((tone & TONES_DCS) && ((tone & TONES_DCS_CODE) == 0x345)) {
        return (uint16_t)((tone & ~TONES_DCS_CODE) | 0x346); // D345 (not a DCS code) in older lists: D346 (#206)
    }
    return ((tone & 0xC000) == 0) ? (uint16_t)codeplug_bcd_to_int(tone) : tone;
}

static uint16_t css_to_codeplug(uint16_t tone)
{
    if ((tone == 0) || (tone == CODEPLUG_CSS_NONE)) {
        return CODEPLUG_CSS_NONE;
    }
    return ((tone & 0xC000) == 0) ? (uint16_t)int_to_bcd(tone) : tone;
}

static uint32_t channel_address(int number)
{
    int index = number - 1;

    if (index < CHANNELS_PER_BANK) {
        return ADDR_CHANNEL_EEPROM + (index * CHANNEL_SIZE);
    }
    index -= CHANNELS_PER_BANK;
    return FLASH_PART_OFFSET + ADDR_CHANNEL_FLASH + (BANK_HEADER_SIZE * (index / CHANNELS_PER_BANK)) +
           (index * CHANNEL_SIZE);
}

// The 56 stored bytes to numbers (frequencies in 10 Hz, tones as numbers)
// The order of the mode key, and the analog modes as stored in opendmr_mode (codeplug.h)
static const uint8_t mode_order[] = {CODEPLUG_MODE_FM, CODEPLUG_MODE_AM, CODEPLUG_MODE_USB, CODEPLUG_MODE_LSB,
                                     CODEPLUG_MODE_DMR, CODEPLUG_MODE_P25, CODEPLUG_MODE_NXDN, CODEPLUG_MODE_M17,
                                     CODEPLUG_MODE_YSF, CODEPLUG_MODE_DSTAR, CODEPLUG_MODE_TETRA};
// opendmr_mode: OPENDMR_MODE_TAG | 1 AM, 2 USB, 3 LSB; anything else FM (the byte was the GD-77's Tx signalling, 0 ..
// 3 in an old codeplug: the tag keeps such a value from being taken for a mode)
static const uint8_t analog_modes[] = {CODEPLUG_MODE_FM, CODEPLUG_MODE_AM, CODEPLUG_MODE_USB, CODEPLUG_MODE_LSB};
#define ANALOG_MODES     ((uint8_t)(sizeof(analog_modes) / sizeof(analog_modes[0])))
#define OPENDMR_MODE_TAG 0xA0
#define OPENDMR_MODE_P25 (OPENDMR_MODE_TAG | 4) // with mode 1 (digital)
#define OPENDMR_MODE_NXDN (OPENDMR_MODE_TAG | 5) // with mode 1 (digital)
#define OPENDMR_MODE_M17 (OPENDMR_MODE_TAG | 6)  // with mode 1 (digital)
#define OPENDMR_MODE_YSF (OPENDMR_MODE_TAG | 7)  // with mode 1 (digital)
#define OPENDMR_MODE_DSTAR (OPENDMR_MODE_TAG | 8) // with mode 1 (digital)
#define OPENDMR_MODE_TETRA (OPENDMR_MODE_TAG | 9) // with mode 1 (digital)
#define MODE_ORDER   ((int)(sizeof(mode_order) / sizeof(mode_order[0])))

const char *codeplug_mode_name(uint8_t mode)
{
    static const char *const names[CODEPLUG_MODES] = {
        [CODEPLUG_MODE_FM] = "FM", [CODEPLUG_MODE_DMR] = "DMR", [CODEPLUG_MODE_AM] = "AM",
        [CODEPLUG_MODE_USB] = "USB", [CODEPLUG_MODE_LSB] = "LSB", [CODEPLUG_MODE_P25] = "P25",
        [CODEPLUG_MODE_NXDN] = "NXDN", [CODEPLUG_MODE_M17] = "M17", [CODEPLUG_MODE_YSF] = "YSF",
        [CODEPLUG_MODE_DSTAR] = "D-STAR", [CODEPLUG_MODE_TETRA] = "TETRA",
    };

    return (mode < CODEPLUG_MODES) ? names[mode] : "FM";
}

uint8_t codeplug_mode_step(uint8_t mode, int direction)
{
    int at = 0;

    while ((at < MODE_ORDER) && (mode_order[at] != mode)) {
        at++;
    }
    at = (at + ((direction < 0) ? (MODE_ORDER - 1) : 1)) % MODE_ORDER;
    return mode_order[at];
}

static void channel_from_codeplug(codeplug_channel_t *channel)
{
    if (channel->mode != 0) {
        channel->mode = (channel->opendmr_mode == OPENDMR_MODE_P25)    ? CODEPLUG_MODE_P25
                        : (channel->opendmr_mode == OPENDMR_MODE_NXDN) ? CODEPLUG_MODE_NXDN
                        : (channel->opendmr_mode == OPENDMR_MODE_M17)  ? CODEPLUG_MODE_M17
                        : (channel->opendmr_mode == OPENDMR_MODE_YSF)  ? CODEPLUG_MODE_YSF
                        : (channel->opendmr_mode == OPENDMR_MODE_DSTAR) ? CODEPLUG_MODE_DSTAR
                        : (channel->opendmr_mode == OPENDMR_MODE_TETRA) ? CODEPLUG_MODE_TETRA
                                                                       : CODEPLUG_MODE_DMR;
    } else {
        uint8_t index = (uint8_t)(channel->opendmr_mode ^ OPENDMR_MODE_TAG);

        channel->mode = (index < ANALOG_MODES) ? analog_modes[index] : CODEPLUG_MODE_FM;
    }
    channel->rx_freq = codeplug_bcd_to_int(channel->rx_freq);
    channel->tx_freq = codeplug_bcd_to_int(channel->tx_freq);
    channel->rx_tone = css_from_codeplug(channel->rx_tone);
    channel->tx_tone = css_from_codeplug(channel->tx_tone);
    channel->not_in_codeplug_flag = 0;
    channel->not_in_codeplug_distance_x10 = -1;
    if (channel->sql > SQUELCH_MAX) {
        channel->sql = SQUELCH_DEFAULT; // not used by the stock firmware: may be anything
    }
}

static void channel_to_codeplug(const codeplug_channel_t *channel, codeplug_channel_t *stored)
{
    memcpy(stored, channel, CHANNEL_SIZE);
    stored->mode = (codeplug_mode_is_digital(channel->mode) ? 1 : 0);
    stored->opendmr_mode = (channel->mode == CODEPLUG_MODE_P25)    ? OPENDMR_MODE_P25
                           : (channel->mode == CODEPLUG_MODE_NXDN) ? OPENDMR_MODE_NXDN
                           : (channel->mode == CODEPLUG_MODE_M17)  ? OPENDMR_MODE_M17
                           : (channel->mode == CODEPLUG_MODE_YSF)  ? OPENDMR_MODE_YSF
                           : (channel->mode == CODEPLUG_MODE_DSTAR) ? OPENDMR_MODE_DSTAR
                           : (channel->mode == CODEPLUG_MODE_TETRA) ? OPENDMR_MODE_TETRA
                                                                   : 0; // FM, DMR: as the CPS writes it
    for (uint8_t i = 1; i < ANALOG_MODES; i++) {
        if (analog_modes[i] == channel->mode) {
            stored->opendmr_mode = (uint8_t)(OPENDMR_MODE_TAG | i);
        }
    }
    stored->rx_freq = int_to_bcd(channel->rx_freq);
    stored->tx_freq = int_to_bcd(channel->tx_freq);
    stored->rx_tone = css_to_codeplug(channel->rx_tone);
    stored->tx_tone = css_to_codeplug(channel->tx_tone);
}

bool codeplug_get_channel(int number, codeplug_channel_t *channel)
{
    if ((number < CODEPLUG_CHANNELS_MIN) || (number > CODEPLUG_CHANNELS_MAX) ||
        !flash_read(channel_address(number), (uint8_t *)channel, CHANNEL_SIZE)) {
        return false;
    }
    channel_from_codeplug(channel);
    return true;
}

// At power off: the last used table (the changes made with the keys on the channel screen are not written:
// channel_screen.c)
static void power_off_save(void)
{
    last_used_save();
}

/*
 * ---- Writing channels, the VFOs ----
 * From codeplug.c codeplugChannelSaveDataForIndex(), codeplugAllChannelsIndexSetUsed(), codeplugGetVFO_ChannelData(),
 * codeplugSetVFO_ChannelData(). flash_write() erases a sector only when its data change.
 */

// RADIO_HARDWARE_FREQUENCY_BANDS (trx.c, not the datasheet ranges): VHF, 220 MHz, UHF, in 10 Hz; and around them
// receive only all the FD6818 tunes to (#585, measured with a HackRF): it locks 15.9 - 629.9 MHz (not 630 - 760;
// above, its "lock" is at half the frequency: not offered). The front end is made for the TX bands: 99 - 200 MHz as
// sensitive as 2 m, under 88 MHz and over 470 MHz 30 - 90 dB less, under 60 and over 560 MHz nothing heard; open for
// those who change the hardware
static const struct {
    uint32_t min;
    uint32_t max;
    bool tx;
} bands[] = {
    {1600000, 13699750, false},
    {13700000, 18000000, true},
    {18000250, 19999750, false},
    {20000000, 27997500, true},
    {28000000, 52000000, true},
    {52000250, 62800000, false},
};

static int band_index(uint32_t frequency)
{
    for (int i = 0; i < (int)(sizeof(bands) / sizeof(bands[0])); i++) {
        if ((frequency >= bands[i].min) && (frequency <= bands[i].max)) {
            return i;
        }
    }
    return -1;
}

bool codeplug_frequency_is_valid(uint32_t frequency)
{
    return band_index(frequency) >= 0;
}

bool codeplug_frequency_can_transmit(uint32_t frequency)
{
    int i = band_index(frequency);

    return (i >= 0) && bands[i].tx;
}

bool codeplug_write_channel(int number, const codeplug_channel_t *channel)
{
    static codeplug_channel_t stored; // not on the UI task stack

    if ((number < CODEPLUG_CHANNELS_MIN) || (number > CODEPLUG_CHANNELS_MAX)) {
        return false;
    }
    channel_to_codeplug(channel, &stored);
    return flash_write(channel_address(number), (const uint8_t *)&stored, CHANNEL_SIZE);
}

// The bit of the channel in the table before its bank, and in the copy of that table here
int codeplug_write_new_channel(const codeplug_channel_t *channel)
{
    int number = CODEPLUG_CHANNELS_MIN;

    while ((number <= CODEPLUG_CHANNELS_MAX) && codeplug_channel_in_use(number)) {
        number++;
    }
    if ((number > CODEPLUG_CHANNELS_MAX) || !codeplug_write_channel(number, channel)) {
        return 0;
    }

    int index = number - 1;
    uint32_t address = bank_header_address(index / CHANNELS_PER_BANK) + ((index % CHANNELS_PER_BANK) / 8);
    uint8_t byte = 0;

    if (!flash_read(address, &byte, 1)) {
        return 0;
    }
    byte |= (uint8_t)(1 << (index % 8));
    if (!flash_write(address, &byte, 1)) {
        return 0;
    }
    // Not codeplug_init(): it would also read back the last used table, which the flash has only as of the last
    // power off (last_used_save())
    channels_in_use[index / 8] |= (uint8_t)(1 << (index % 8));
    channel_total++;
    return number;
}

bool codeplug_read_vfo(int vfo, codeplug_channel_t *channel)
{
    if ((vfo != CODEPLUG_VFO_A) && (vfo != CODEPLUG_VFO_B)) {
        return false;
    }

    bool ok = flash_read(ADDR_VFO_A + (vfo * CHANNEL_SIZE), (uint8_t *)channel, CHANNEL_SIZE);

    channel_from_codeplug(channel);
    channel->not_in_codeplug_flag = ((vfo == CODEPLUG_VFO_A) ? 0x01 : 0x03);
    if (!ok || !codeplug_frequency_is_valid(channel->rx_freq) || !codeplug_frequency_is_valid(channel->tx_freq)) {
        channel->mode = CODEPLUG_MODE_FM;
        channel->rx_freq = channel->tx_freq = VFO_DEFAULT_FREQUENCY;
        channel->rx_tone = channel->tx_tone = CODEPLUG_CSS_NONE;
        channel->sql = SQUELCH_DEFAULT;
        channel->vfo_flag5 &= (uint8_t)~VFO_STEP_MASK; // the first step, 2.5 kHz
    }
    return ok;
}

bool codeplug_write_vfo(int vfo, const codeplug_channel_t *channel)
{
    static codeplug_channel_t stored;

    if ((vfo != CODEPLUG_VFO_A) && (vfo != CODEPLUG_VFO_B)) {
        return false;
    }
    channel_to_codeplug(channel, &stored);
    return flash_write(ADDR_VFO_A + (vfo * CHANNEL_SIZE), (const uint8_t *)&stored, CHANNEL_SIZE);
}

// The power byte of every channel in use and of both VFOs, in one batch: a sector erased once, and only when one of
// its bytes changes (a few seconds for a full codeplug); the number of channels
int codeplug_set_all_power(uint8_t power)
{
    const uint32_t at = offsetof(codeplug_channel_t, libre_dmr_power);
    int count = 0;
    bool ok = true;

    flash_batch_start();
    for (int number = CODEPLUG_CHANNELS_MIN; ok && (number <= CODEPLUG_CHANNELS_MAX); number++) {
        if (codeplug_channel_in_use(number)) {
            ok = flash_write(channel_address(number) + at, &power, 1);
            count++;
        }
    }
    for (int vfo = CODEPLUG_VFO_A; ok && (vfo <= CODEPLUG_VFO_B); vfo++) {
        ok = flash_write(ADDR_VFO_A + (vfo * CHANNEL_SIZE) + at, &power, 1);
    }
    return (flash_batch_end() && ok) ? count : -1;
}

/*
 * ---- Contacts, DTMF contacts, RX group lists ----
 * From codeplug.c codeplugInitContactsCache(), codeplugContactSaveDataForIndex(), codeplugRxGroupGetDataForIndex()...
 * Contacts: 24 bytes each from ADDR_CONTACTS in the flash part, free when the first byte of the name is 0xFF.
 * DTMF contacts: 32 bytes each in the EEPROM part, free when the first byte is 0xFF, or 0x00 (the last one held the
 * zone basic data in codeplugs from before 63 DTMF contacts). RX group lists: a byte a list from ADDR_RX_GROUP_LENGTH
 * (0: not in use), the lists of 80 bytes from ADDR_RX_GROUP.
 */

#define ADDR_CONTACTS        (FLASH_PART_OFFSET + 0x87620)
#define ADDR_RX_GROUP_LENGTH (FLASH_PART_OFFSET + 0x8D620)
#define ADDR_RX_GROUP        (FLASH_PART_OFFSET + 0x8D6A0)
#define ADDR_DTMF_CONTACTS   0x02F88
#define CONTACT_SIZE         24
#define CONTACT_HEADER_SIZE  21 // name, number, call type
#define CONTACTS_PER_READ    8  // the scan reads this many at once (192 bytes of stack)
#define DTMF_CONTACT_SIZE    32
#define RX_GROUP_SIZE        80
#define CONTACT_FREE         0xFFFFFFFFUL
#define CONTACT_TYPE_SHIFT   24
#define CONTACT_ID_MASK      0xFFFFFFUL

_Static_assert(offsetof(codeplug_contact_t, index) == CONTACT_SIZE, "a contact is 24 bytes in the codeplug");
_Static_assert(sizeof(codeplug_dtmf_contact_t) == DTMF_CONTACT_SIZE, "a DTMF contact is 32 bytes in the codeplug");
_Static_assert(offsetof(codeplug_rx_group_t, contacts) + (CODEPLUG_RX_GROUP_STORED * 2) == RX_GROUP_SIZE,
               "an RX group list is 80 bytes");

// TG list places 33 .. 64 (#525): custom data block CUSTOM_DATA_TYPE_RX_GROUP_MORE, a version byte (1), 3 reserved,
// then 32 contact numbers (little endian) a list, 0 (or 0xFFFF) after the last one; read only after a full record
#define RX_GROUP_MORE         (CODEPLUG_RX_GROUP_CONTACTS - CODEPLUG_RX_GROUP_STORED)
#define RX_GROUP_MORE_HEADER  4
#define RX_GROUP_MORE_VERSION 1
#define RX_GROUP_MORE_LENGTH  (RX_GROUP_MORE_HEADER + (CODEPLUG_RX_GROUPS_MAX * RX_GROUP_MORE * 2))

// A contact: its number | its call type << 24, CONTACT_FREE when free (4 KB; the original keeps 8 KB). The lists and
// the lookups of the callers use it instead of reading the flash
static uint32_t contacts[CODEPLUG_CONTACTS_MAX];
static uint16_t contact_counts[CODEPLUG_CALL_TYPES];
static uint64_t dtmf_in_use; // bit n: DTMF contact n + 1
static uint8_t rx_group_lengths[CODEPLUG_RX_GROUPS_MAX];

static uint32_t contact_entry(const codeplug_contact_t *contact)
{
    if (((uint8_t)contact->name[0] == 0xFF) || (contact->call_type >= CODEPLUG_CALL_TYPES)) {
        return CONTACT_FREE;
    }
    return (contact->id & CONTACT_ID_MASK) | ((uint32_t)contact->call_type << CONTACT_TYPE_SHIFT);
}

// Only the UI task changes the table, the DMR receive will read it: an entry and the counts change at once
static void set_entry(int index, uint32_t entry)
{
    uint32_t old = contacts[index - 1];

    taskENTER_CRITICAL();
    if (old != CONTACT_FREE) {
        contact_counts[old >> CONTACT_TYPE_SHIFT]--;
    }
    if (entry != CONTACT_FREE) {
        contact_counts[entry >> CONTACT_TYPE_SHIFT]++;
    }
    contacts[index - 1] = entry;
    taskEXIT_CRITICAL();
}

void codeplug_contacts_init(void)
{
    uint8_t buffer[CONTACTS_PER_READ * CONTACT_SIZE];

    memset(contact_counts, 0, sizeof(contact_counts));
    for (int first = 0; first < CODEPLUG_CONTACTS_MAX; first += CONTACTS_PER_READ) {
        if (!flash_read(ADDR_CONTACTS + (first * CONTACT_SIZE), buffer, sizeof(buffer))) {
            memset(buffer, 0xFF, sizeof(buffer));
        }
        for (int i = 0; i < CONTACTS_PER_READ; i++) {
            codeplug_contact_t contact;

            memcpy(&contact, &buffer[i * CONTACT_SIZE], CONTACT_HEADER_SIZE);
            contact.id = codeplug_bcd_to_int(swap32(contact.id));
            contacts[first + i] = contact_entry(&contact);
            if (contacts[first + i] != CONTACT_FREE) {
                contact_counts[contact.call_type]++;
            }
        }
    }

    dtmf_in_use = 0;
    for (int i = 0; i < CODEPLUG_DTMF_CONTACTS_MAX; i++) {
        uint8_t first_byte;

        if (flash_read(ADDR_DTMF_CONTACTS + (i * DTMF_CONTACT_SIZE), &first_byte, 1) && (first_byte != 0xFF) &&
            (first_byte != 0x00)) {
            dtmf_in_use |= (1ULL << i);
        }
    }

    if (!flash_read(ADDR_RX_GROUP_LENGTH, rx_group_lengths, sizeof(rx_group_lengths))) {
        memset(rx_group_lengths, 0, sizeof(rx_group_lengths));
    }
}

int codeplug_contact_count(int call_type)
{
    if (call_type < 0) {
        return contact_counts[CODEPLUG_CALL_GROUP] + contact_counts[CODEPLUG_CALL_PRIVATE] +
               contact_counts[CODEPLUG_CALL_ALL];
    }
    return (call_type < CODEPLUG_CALL_TYPES) ? contact_counts[call_type] : 0;
}

int codeplug_contact_at(int position, int call_type)
{
    for (int i = 0; (i < CODEPLUG_CONTACTS_MAX) && (position >= 0); i++) {
        if ((contacts[i] != CONTACT_FREE) &&
            ((call_type < 0) || ((int)(contacts[i] >> CONTACT_TYPE_SHIFT) == call_type)) && (position-- == 0)) {
            return i + 1;
        }
    }
    return 0;
}

bool codeplug_get_contact(int index, codeplug_contact_t *contact)
{
    if ((index < CODEPLUG_CONTACTS_MIN) || (index > CODEPLUG_CONTACTS_MAX) ||
        !flash_read(ADDR_CONTACTS + ((index - 1) * CONTACT_SIZE), (uint8_t *)contact, CONTACT_SIZE)) {
        return false;
    }
    contact->id = codeplug_bcd_to_int(swap32(contact->id));
    contact->index = index;
    return true;
}

int codeplug_contact_timeslot(const codeplug_contact_t *contact)
{
    if (contact->ts_override & CODEPLUG_CONTACT_NO_TS_OVERRIDE) {
        return 0;
    }
    return (contact->ts_override & CODEPLUG_CONTACT_TS2) ? 2 : 1;
}

int codeplug_contact_find(uint32_t id, int call_type, int timeslot)
{
    int first = 0;

    id &= CONTACT_ID_MASK;
    for (int i = 0; i < CODEPLUG_CONTACTS_MAX; i++) {
        uint32_t entry = contacts[i];

        if ((entry == CONTACT_FREE) || ((entry & CONTACT_ID_MASK) != id) ||
            ((id != CODEPLUG_CONTACT_ID_MAX) && ((int)(entry >> CONTACT_TYPE_SHIFT) != call_type))) {
            continue;
        }
        if (timeslot == 0) {
            return i + 1;
        }

        // Only that byte of the contact: the override is not in the table
        codeplug_contact_t c;

        if (flash_read(ADDR_CONTACTS + (i * CONTACT_SIZE) + offsetof(codeplug_contact_t, ts_override), &c.ts_override,
                       1) &&
            (codeplug_contact_timeslot(&c) == timeslot)) {
            return i + 1;
        }
        if (first == 0) {
            first = i + 1;
        }
    }
    return first;
}

int codeplug_contact_find_same(const codeplug_contact_t *contact, int except_index)
{
    uint32_t entry = contact_entry(contact);
    int timeslot = codeplug_contact_timeslot(contact);

    for (int i = 0; (i < CODEPLUG_CONTACTS_MAX) && (entry != CONTACT_FREE); i++) {
        codeplug_contact_t other;

        if ((contacts[i] == entry) && ((i + 1) != except_index) &&
            flash_read(ADDR_CONTACTS + (i * CONTACT_SIZE) + offsetof(codeplug_contact_t, ts_override),
                       &other.ts_override, 1) &&
            (codeplug_contact_timeslot(&other) == timeslot)) {
            return i + 1;
        }
    }
    return 0;
}

int codeplug_contact_free_index(void)
{
    for (int i = 0; i < CODEPLUG_CONTACTS_MAX; i++) {
        if (contacts[i] == CONTACT_FREE) {
            return i + 1;
        }
    }
    return 0;
}

bool codeplug_save_contact(int index, const codeplug_contact_t *contact)
{
    codeplug_contact_t stored;

    if ((index < CODEPLUG_CONTACTS_MIN) || (index > CODEPLUG_CONTACTS_MAX)) {
        return false;
    }
    memcpy(&stored, contact, CONTACT_SIZE);
    stored.id = swap32(int_to_bcd(contact->id & CONTACT_ID_MASK));
    if (!flash_write(ADDR_CONTACTS + ((index - 1) * CONTACT_SIZE), (const uint8_t *)&stored, CONTACT_SIZE)) {
        return false;
    }
    set_entry(index, contact_entry(contact));
    return true;
}

// As the main firmware: the name and the call type 0xFF, the number 0
bool codeplug_delete_contact(int index)
{
    codeplug_contact_t contact;

    memset(&contact, 0xFF, sizeof(contact));
    contact.id = 0;
    return codeplug_save_contact(index, &contact);
}

// A list read or written by the UI task (codeplug_contact_in_rx_group(), codeplug_save_rx_group()): 148 bytes, one
// for both, not on the stack
static codeplug_rx_group_t ui_group;

bool codeplug_contact_in_rx_group(int index)
{
    codeplug_rx_group_t *g = &ui_group;

    for (int number = 1; number <= CODEPLUG_RX_GROUPS_MAX; number++) {
        if (!codeplug_get_rx_group(number, g)) {
            continue;
        }
        for (int i = 0; i < g->contact_count; i++) {
            if (g->contacts[i] == index) {
                return true;
            }
        }
    }
    return false;
}

int codeplug_dtmf_contact_count(void)
{
    return __builtin_popcountll(dtmf_in_use);
}

bool codeplug_get_dtmf_contact(int position, codeplug_dtmf_contact_t *contact)
{
    for (int i = 0; (i < CODEPLUG_DTMF_CONTACTS_MAX) && (position >= 0); i++) {
        if (((dtmf_in_use >> i) & 1) && (position-- == 0)) {
            return flash_read(ADDR_DTMF_CONTACTS + (i * DTMF_CONTACT_SIZE), (uint8_t *)contact, DTMF_CONTACT_SIZE);
        }
    }
    memset(contact, 0xFF, sizeof(*contact));
    return false;
}

// The signalling DTMF settings (0x1400 in the EEPROM part), the durations at 0x72. The default codeplugs had 128 as the
// tail: above 1 s it is 500 ms. A codeplug from elsewhere can have anything there (0xFF: 25.5 s before the first
// digit, * 2.55 s longer; #177), so the delay and the extra times are kept to 1 s too; a rate out of 1 .. 10 (0xFF,
// or an unread one) is 5 digits a second, as our CPS writes it (2 made a node number take 4 s: #177). Our CPS edits
// them too (Radio settings, DTMF)
#define ADDR_DTMF_DURATIONS (0x1400 + 0x72)
#define DTMF_TAIL_MAX       10
#define DTMF_TAIL_DEFAULT   5
#define DTMF_RATE_DEFAULT   5
#define DTMF_RATE_MAX       10
#define DTMF_DELAY_MAX      10  // x 100 ms
#define DTMF_DELAY_DEFAULT  5
#define DTMF_EXTRA_MAX      100 // x 10 ms

_Static_assert(sizeof(codeplug_dtmf_durations_t) == 5, "the DTMF durations are 5 bytes in the codeplug");

void codeplug_get_dtmf_durations(codeplug_dtmf_durations_t *durations)
{
    if (!flash_read(ADDR_DTMF_DURATIONS, (uint8_t *)durations, sizeof(*durations))) {
        memset(durations, 0, sizeof(*durations));
    }
    if (durations->tail > DTMF_TAIL_MAX) {
        durations->tail = DTMF_TAIL_DEFAULT;
    }
    if ((durations->rate < 1) || (durations->rate > DTMF_RATE_MAX)) {
        durations->rate = DTMF_RATE_DEFAULT;
    }
    if (durations->first_digit_delay > DTMF_DELAY_MAX) {
        durations->first_digit_delay = DTMF_DELAY_DEFAULT;
    }
    if (durations->first_duration > DTMF_EXTRA_MAX) {
        durations->first_duration = 0;
    }
    if (durations->other_duration > DTMF_EXTRA_MAX) {
        durations->other_duration = 0;
    }
}

// codeplugAPRSGetDataForIndex(): valid when named and with the magic version
#define ADDR_APRS_CONFIGS  0x1588
// Version 3 (0x4153) is version 2 plus the "Beaconing Silently" flag (flags bit 2) of the 2025 CPS: same layout
#define APRS_MAGIC_VERSION   0x4152
#define APRS_MAGIC_VERSION_3 0x4153

_Static_assert(sizeof(codeplug_aprs_config_t) == 64, "an APRS configuration is 64 bytes in the codeplug");

bool codeplug_get_aprs_config(int index, codeplug_aprs_config_t *config)
{
    if ((index < 1) || (index > CODEPLUG_APRS_CONFIGS_MAX) ||
        !flash_read(ADDR_APRS_CONFIGS + ((index - 1) * sizeof(*config)), (uint8_t *)config, sizeof(*config))) {
        return false;
    }
    uint16_t magic = (uint16_t)(config->magic[0] | (config->magic[1] << 8));

    return ((uint8_t)config->name[0] != 0xFF) &&
           ((magic == APRS_MAGIC_VERSION) || (magic == APRS_MAGIC_VERSION_3));
}

// The address of list number's places 33 .. 64 in their block; 0: no block (made when make), or another version
static uint32_t rx_group_more(int number, bool make)
{
    uint32_t length = 0;
    uint32_t address = custom_data_find(CUSTOM_DATA_TYPE_RX_GROUP_MORE, &length);
    uint8_t version = 0;

    if ((address == 0) && make && custom_data_write(CUSTOM_DATA_TYPE_RX_GROUP_MORE, NULL, RX_GROUP_MORE_LENGTH)) {
        address = custom_data_find(CUSTOM_DATA_TYPE_RX_GROUP_MORE, &length);
    }
    if ((address == 0) || (length != RX_GROUP_MORE_LENGTH) || !flash_read(address, &version, 1)) {
        return 0;
    }
    if ((version == 0xFF) && make) { // made just now (or by a CPS before it wrote one)
        version = RX_GROUP_MORE_VERSION;
        if (!flash_write(address, &version, 1)) {
            return 0;
        }
    }
    if (version != RX_GROUP_MORE_VERSION) {
        return 0;
    }
    return address + RX_GROUP_MORE_HEADER + (uint32_t)((number - 1) * RX_GROUP_MORE * 2);
}

bool codeplug_get_rx_group(int number, codeplug_rx_group_t *group)
{
    memset(group, 0, sizeof(*group));
    if ((number < 1) || (number > CODEPLUG_RX_GROUPS_MAX) || (rx_group_lengths[number - 1] == 0) ||
        !flash_read(ADDR_RX_GROUP + ((number - 1) * RX_GROUP_SIZE), (uint8_t *)group, RX_GROUP_SIZE)) {
        return false;
    }
    // The places after the last contact are 0
    while ((group->contact_count < CODEPLUG_RX_GROUP_STORED) && (group->contacts[group->contact_count] != 0)) {
        group->contact_count++;
    }
    uint32_t more = (group->contact_count == CODEPLUG_RX_GROUP_STORED) ? rx_group_more(number, false) : 0;

    if ((more != 0) && flash_read(more, (uint8_t *)&group->contacts[CODEPLUG_RX_GROUP_STORED], RX_GROUP_MORE * 2)) {
        while ((group->contact_count < CODEPLUG_RX_GROUP_CONTACTS) && (group->contacts[group->contact_count] != 0) &&
               (group->contacts[group->contact_count] <= CODEPLUG_CONTACTS_MAX)) {
            group->contact_count++;
        }
    }
    memset(&group->contacts[group->contact_count], 0,
           (size_t)(CODEPLUG_RX_GROUP_CONTACTS - group->contact_count) * sizeof(group->contacts[0]));
    return true;
}

// The list's contacts as given (contact_count of them, the places after them 0) and its length byte (the contacts + 1,
// as the CPS writes it): one batch, the two are in the same sector. Places 33 .. 64 into their block, made for a list
// longer than 32 (else cleared, when there is one)
bool codeplug_save_rx_group(int number, const codeplug_rx_group_t *group)
{
    codeplug_rx_group_t *stored = &ui_group;
    int count = group->contact_count;

    if ((number < 1) || (number > CODEPLUG_RX_GROUPS_MAX) || (count < 0) || (count > CODEPLUG_RX_GROUP_CONTACTS)) {
        return false;
    }
    *stored = *group;
    memset(&stored->contacts[count], 0, (size_t)(CODEPLUG_RX_GROUP_CONTACTS - count) * sizeof(stored->contacts[0]));

    uint32_t more = rx_group_more(number, count > CODEPLUG_RX_GROUP_STORED);

    if ((count > CODEPLUG_RX_GROUP_STORED) && (more == 0)) {
        return false; // no room for the block
    }
    if ((more != 0) &&
        !flash_write(more, (const uint8_t *)&stored->contacts[CODEPLUG_RX_GROUP_STORED], RX_GROUP_MORE * 2)) {
        return false;
    }

    uint8_t length = (uint8_t)(((count > CODEPLUG_RX_GROUP_STORED) ? CODEPLUG_RX_GROUP_STORED : count) + 1);

    flash_batch_start();
    bool ok = flash_write(ADDR_RX_GROUP + ((number - 1) * RX_GROUP_SIZE), (const uint8_t *)stored, RX_GROUP_SIZE) &&
              flash_write(ADDR_RX_GROUP_LENGTH + (number - 1), &length, 1);

    if (!flash_batch_end() || !ok) {
        return false;
    }
    rx_group_lengths[number - 1] = length;
    return true;
}

bool codeplug_rx_group_in_use(int number)
{
    return (number >= 1) && (number <= CODEPLUG_RX_GROUPS_MAX) && (rx_group_lengths[number - 1] != 0);
}

bool codeplug_rx_group_name(int number, char name[CODEPLUG_NAME_LENGTH])
{
    return codeplug_rx_group_in_use(number) &&
           flash_read(ADDR_RX_GROUP + ((number - 1) * RX_GROUP_SIZE), (uint8_t *)name, CODEPLUG_NAME_LENGTH);
}

int codeplug_rx_group_contact(int number, int position)
{
    uint16_t index = 0;
    uint32_t address;

    if (!codeplug_rx_group_in_use(number) || (position < 0) || (position >= CODEPLUG_RX_GROUP_CONTACTS)) {
        return 0;
    }
    if (position >= CODEPLUG_RX_GROUP_STORED) { // after a full record only
        if ((codeplug_rx_group_contact(number, CODEPLUG_RX_GROUP_STORED - 1) == 0) ||
            ((address = rx_group_more(number, false)) == 0)) {
            return 0;
        }
        address += (uint32_t)((position - CODEPLUG_RX_GROUP_STORED) * 2);
    } else {
        address = ADDR_RX_GROUP + ((number - 1) * RX_GROUP_SIZE) + CODEPLUG_NAME_LENGTH + (uint32_t)(position * 2);
    }
    if (!flash_read(address, (uint8_t *)&index, sizeof(index)) || (index > CODEPLUG_CONTACTS_MAX)) {
        return 0;
    }
    return index;
}

// From the length byte (the contacts + 1) up to 32, the places 33 .. 64 read after it
int codeplug_rx_group_count(int number)
{
    uint16_t more[RX_GROUP_MORE];
    int count;

    if (!codeplug_rx_group_in_use(number)) {
        return 0;
    }
    count = rx_group_lengths[number - 1] - 1;
    if (count < CODEPLUG_RX_GROUP_STORED) {
        return (count > 0) ? count : 0;
    }
    count = CODEPLUG_RX_GROUP_STORED;

    uint32_t address = rx_group_more(number, false);

    if ((address != 0) && flash_read(address, (uint8_t *)more, sizeof(more))) {
        for (int i = 0; (i < RX_GROUP_MORE) && (more[i] != 0) && (more[i] <= CODEPLUG_CONTACTS_MAX); i++) {
            count++;
        }
    }
    return count;
}
