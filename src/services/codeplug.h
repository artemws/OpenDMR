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

#ifndef DM32_CODEPLUG_H
#define DM32_CODEPLUG_H

#include <stdbool.h>
#include <stdint.h>

// The codeplug (channels, zones...) in the data flash window, written by the CPS. Format of the GD-77 / OpenGD77
// codeplug as the main firmware reads it (OpenDM32 codeplug.c); names after docs/coding-style.md.

#define CODEPLUG_CHANNELS_MIN  1
#define CODEPLUG_CHANNELS_MAX  1024
#define CODEPLUG_ZONE_CHANNELS 80 // the most per zone (OpenGD77 format; 16 in the original one)
#define CODEPLUG_NAME_LENGTH   16
#define CODEPLUG_CSS_NONE      0xFFFF

// The codeplug knows FM (0) and DMR (1). AM, USB and LSB (receive only) are stored as an analog channel (0, what the
// CPS shows) with the mode in the byte the OpenGD77 format leaves unused (opendmr_mode: 0xA1 AM, 0xA2 USB, 0xA3 LSB,
// anything else FM); P25 as a digital one (1: the CPS shows DMR) with opendmr_mode 0xA4, NXDN (NXDN48, receive only)
// the same with 0xA5, M17 with 0xA6, YSF (System Fusion, V/D mode 2) with 0xA7, D-STAR with 0xA8, TETRA (the
// downlink's cell, receive only, #669) with 0xA9
typedef enum {
    CODEPLUG_MODE_FM = 0,
    CODEPLUG_MODE_DMR = 1,
    CODEPLUG_MODE_AM = 2,
    CODEPLUG_MODE_USB = 3,
    CODEPLUG_MODE_LSB = 4,
    CODEPLUG_MODE_P25 = 5,
    CODEPLUG_MODE_NXDN = 6,
    CODEPLUG_MODE_M17 = 7,
    CODEPLUG_MODE_YSF = 8,
    CODEPLUG_MODE_DSTAR = 9,
    CODEPLUG_MODE_TETRA = 10,
    CODEPLUG_MODES
} codeplug_mode_t;

static inline bool codeplug_mode_is_analog(uint8_t mode)
{
    return (mode != CODEPLUG_MODE_DMR) && (mode != CODEPLUG_MODE_P25) && (mode != CODEPLUG_MODE_NXDN) &&
           (mode != CODEPLUG_MODE_M17) && (mode != CODEPLUG_MODE_YSF) && (mode != CODEPLUG_MODE_DSTAR) &&
           (mode != CODEPLUG_MODE_TETRA);
}

// DMR, P25, NXDN, M17, YSF, D-STAR and TETRA: the FD6818 set up as for DMR (the HR_C7000 demodulates 4FSK; the software
// receivers: it records the discriminator)
static inline bool codeplug_mode_is_digital(uint8_t mode)
{
    return !codeplug_mode_is_analog(mode);
}

static inline bool codeplug_mode_is_ssb(uint8_t mode)
{
    return (mode == CODEPLUG_MODE_USB) || (mode == CODEPLUG_MODE_LSB);
}

// AM, USB and LSB are receive only: the FD6818 modulates FM only; TETRA too (pi/4-DQPSK, and a cell's terminals
// registered)
static inline bool codeplug_mode_can_transmit(uint8_t mode)
{
    return (mode == CODEPLUG_MODE_FM) || (mode == CODEPLUG_MODE_DMR) || (mode == CODEPLUG_MODE_P25) ||
           (mode == CODEPLUG_MODE_NXDN) || (mode == CODEPLUG_MODE_M17) || (mode == CODEPLUG_MODE_YSF) ||
           (mode == CODEPLUG_MODE_DSTAR) || codeplug_mode_is_ssb(mode); // SSB: a test (ssb_tx.c)
}

// "FM", "DMR", "AM", "USB", "LSB", "P25", "NXDN", "M17", "YSF", "D-STAR", "TETRA"
const char *codeplug_mode_name(uint8_t mode);
// the mode key's order: FM, AM, USB, LSB, DMR, P25, NXDN, M17, YSF, D-STAR, TETRA
uint8_t codeplug_mode_step(uint8_t mode, int direction);

// A channel as stored (56 bytes), then two values worked out when it is read
typedef struct {
    char name[CODEPLUG_NAME_LENGTH]; // 0xFF filled
    uint32_t rx_freq;                // 10 Hz units once read (BCD in the flash)
    uint32_t tx_freq;
    uint8_t mode; // codeplug_mode_t once read
    uint8_t libre_dmr_power;
    uint8_t location_lat0;
    uint8_t tot; // 15 s units
    uint8_t location_lat1;
    uint8_t location_lat2;
    uint8_t location_lon0;
    uint8_t location_lon1;
    uint16_t rx_tone; // CTCSS: Hz * 10 once read; DCS: flags and octal digits; CODEPLUG_CSS_NONE
    uint16_t tx_tone;
    uint8_t location_lon2;
    uint8_t opendmr_mode; // unused in the OpenGD77 format: AM, USB, LSB (codeplug_mode_t comment); read: as stored
    uint8_t libre_dmr_flag1;
    uint8_t rx_signaling;
    uint8_t arts_interval;
    uint8_t encrypt;
    uint8_t unused2;
    uint8_t rx_group_list;
    uint8_t tx_colour;
    uint8_t aprs_config_index;
    uint16_t contact;
    uint8_t flag1;
    uint8_t flag2; // 0x40: timeslot 2
    uint8_t flag3;
    uint8_t flag4; // 0x80 power, 0x40 VOX, 0x04 Rx only, 0x02 bandwidth 25 kHz, 0x01 squelch
    uint16_t vfo_offset_freq;
    uint8_t vfo_flag5;
    uint8_t sql;
    uint8_t not_in_codeplug_flag; // 0x01: a VFO; CODEPLUG_IDENTIFY
    int not_in_codeplug_distance_x10;
} codeplug_channel_t;

// not_in_codeplug_flag: the channel only received to tell its digital mode (ident_radio.c, mode DMR for the RF set-up)
#define CODEPLUG_IDENTIFY 0x80

// P25 channels (and VFOs): the NAC, 12 bits, in the bytes DMR's colour code and the unused one hold (P25 has no colour
// code): low 8 bits in tx_colour, high 4 in unused2 with 0xA0 over them (0x00 / 0xFF from the CPS: not set, 293)
#define CODEPLUG_P25_NAC_DEFAULT 0x293 // the P25 default
#define CODEPLUG_P25_NAC_RX_ANY  0xF7E // receive: any NAC (0xF7F too, the repeater's)
#define CODEPLUG_P25_NAC_MAX     0xFFF
// A P25 trunked system's control channel (channel details, P25 trunking): trunk following takes its grants
// (p25_radio.c), it never transmits. NXDN96 (channel details, Rate): an NXDN channel at 9600 bps (4800 symbols/s,
// 12.5 kHz); without it NXDN48. VW (channel details, Rate): a YSF channel that transmits Voice FR (VW, IMBE) instead of
// DN (V/D mode 2); either is received. flag3 (byte 50), used by nothing else; the
// CPS keeps it. A bit of its own, not the bandwidth's (flag4 0x02): the bandwidth row doesn't choose the rate, and a
// P25 control channel switched to NXDN is NXDN48
#define CODEPLUG_FLAG3_P25_TRUNK 0x01
#define CODEPLUG_FLAG3_NXDN96    0x02
#define CODEPLUG_FLAG3_YSF_VW    0x04
#define CODEPLUG_FLAG4_RX_ONLY   0x04
// DMR Enhanced Privacy (docs/dmr-ep.md): the key slot (0 - 7, the custom data block CUSTOM_DATA_TYPE_DMR_KEYS) a DMR
// channel transmits with, in flag3: bit 3 on, the slot in bits 4 - 6, bit 7 a tag (a channel of another CPS with
// those bits otherwise set is not one). The CPS writes it
#define CODEPLUG_FLAG3_EP        0x08
#define CODEPLUG_FLAG3_EP_SLOT   0x70
#define CODEPLUG_FLAG3_EP_TAG    0x80
#define CODEPLUG_EP_SLOT_NONE    (-1)
static inline bool codeplug_channel_p25_trunk(const codeplug_channel_t *channel)
{
    return (channel->mode == CODEPLUG_MODE_P25) && (channel->flag3 & CODEPLUG_FLAG3_P25_TRUNK);
}
static inline int codeplug_channel_ep_slot(const codeplug_channel_t *channel)
{
    if ((channel->mode != CODEPLUG_MODE_DMR) ||
        ((channel->flag3 & (CODEPLUG_FLAG3_EP | CODEPLUG_FLAG3_EP_TAG)) != (CODEPLUG_FLAG3_EP | CODEPLUG_FLAG3_EP_TAG))) {
        return CODEPLUG_EP_SLOT_NONE;
    }
    return (channel->flag3 & CODEPLUG_FLAG3_EP_SLOT) >> 4;
}
static inline bool codeplug_channel_nxdn96(const codeplug_channel_t *channel)
{
    return (channel->mode == CODEPLUG_MODE_NXDN) && (channel->flag3 & CODEPLUG_FLAG3_NXDN96);
}
static inline bool codeplug_channel_ysf_vw(const codeplug_channel_t *channel)
{
    return (channel->mode == CODEPLUG_MODE_YSF) && (channel->flag3 & CODEPLUG_FLAG3_YSF_VW);
}
// Never transmits: RX only, or a P25 control channel
static inline bool codeplug_channel_rx_only(const codeplug_channel_t *channel)
{
    return (channel->flag4 & CODEPLUG_FLAG4_RX_ONLY) || codeplug_channel_p25_trunk(channel);
}
static inline uint16_t codeplug_p25_nac(const codeplug_channel_t *channel)
{
    if ((channel->unused2 & 0xF0) != 0xA0) {
        return CODEPLUG_P25_NAC_DEFAULT;
    }
    return (uint16_t)(((channel->unused2 & 0x0F) << 8) | channel->tx_colour);
}
// A channel's own DMR ID (OpenGD77's optional DMR ID: libre_dmr_flag1 0x80, the ID in rx_signaling, arts_interval,
// encrypt), 0 if it has none: transmitted instead of the radio's (dmr_compat_set_channel(), #194)
#define CODEPLUG_FLAG1_OPTIONAL_DMR_ID 0x80
static inline uint32_t codeplug_channel_dmr_id(const codeplug_channel_t *channel)
{
    if (!(channel->libre_dmr_flag1 & CODEPLUG_FLAG1_OPTIONAL_DMR_ID)) {
        return 0;
    }
    return ((uint32_t)channel->rx_signaling << 16) | ((uint32_t)channel->arts_interval << 8) | channel->encrypt;
}
// DMR's colour code: the low 4 bits of tx_colour, as the radio uses it (dmr_compat.c). The byte is P25's NAC (above)
// or NXDN's RAN as well: a VFO used in P25 keeps 0x93 there (NAC 0x293), colour code 3; shown whole it was "CC147",
// too wide for the status bar, nothing shown
static inline uint8_t codeplug_colour_code(const codeplug_channel_t *channel)
{
    return channel->tx_colour & 0x0F;
}
static inline void codeplug_set_p25_nac(codeplug_channel_t *channel, uint16_t nac)
{
    channel->tx_colour = (uint8_t)nac;
    channel->unused2 = (uint8_t)(0xA0 | ((nac >> 8) & 0x0F));
}

// NXDN channels (and VFOs): the RAN, 0 - 63, in DMR's colour code byte (a channel from the OpenGD77 CPS: its colour
// code, 0 - 15); out of range (a P25 NAC's low byte, 0xFF): 1. RAN 0: any received (nxdn_radio.c), 0 transmitted
#define CODEPLUG_NXDN_RAN_DEFAULT 1
#define CODEPLUG_NXDN_RAN_MAX     63
static inline uint8_t codeplug_nxdn_ran(const codeplug_channel_t *channel)
{
    return (channel->tx_colour <= CODEPLUG_NXDN_RAN_MAX) ? channel->tx_colour : CODEPLUG_NXDN_RAN_DEFAULT;
}
static inline void codeplug_set_nxdn_ran(codeplug_channel_t *channel, uint8_t ran)
{
    channel->tx_colour = (ran <= CODEPLUG_NXDN_RAN_MAX) ? ran : CODEPLUG_NXDN_RAN_DEFAULT;
}

// M17 channels (and VFOs): the CAN (channel access number), 0 - 15, in DMR's colour code byte (as NXDN's RAN); out
// of range (a P25 NAC's low byte, a RAN over 15): 0. Transmitted in the LSF; any received (m17_radio.c)
#define CODEPLUG_M17_CAN_MAX 15
static inline uint8_t codeplug_m17_can(const codeplug_channel_t *channel)
{
    return (channel->tx_colour <= CODEPLUG_M17_CAN_MAX) ? channel->tx_colour : 0;
}
static inline void codeplug_set_m17_can(codeplug_channel_t *channel, uint8_t can)
{
    channel->tx_colour = (can <= CODEPLUG_M17_CAN_MAX) ? can : 0;
}

// YSF channels (and VFOs): the DG-ID, 0 - 99, in the same byte, as P25's NAC with a tag in unused2 (0xB0): without
// it (a DMR colour code, a NAC, a RAN there) 0, the default: a VFO switched from DMR colour code 1 sent DG-ID 1, which
// a hotspot's DG-ID gateway takes as a room. Transmitted in the FICH's squelch code field; any received (ysf_radio.c)
#define CODEPLUG_YSF_DGID_MAX 99
#define CODEPLUG_YSF_DGID_TAG 0xB0
static inline uint8_t codeplug_ysf_dgid(const codeplug_channel_t *channel)
{
    return ((channel->unused2 == CODEPLUG_YSF_DGID_TAG) && (channel->tx_colour <= CODEPLUG_YSF_DGID_MAX))
               ? channel->tx_colour
               : 0;
}
static inline void codeplug_set_ysf_dgid(codeplug_channel_t *channel, uint8_t dgid)
{
    channel->tx_colour = (dgid <= CODEPLUG_YSF_DGID_MAX) ? dgid : 0;
    channel->unused2 = CODEPLUG_YSF_DGID_TAG;
}

// D-STAR channels (and VFOs): bit 0 of the same byte, with its own tag in unused2 (0xB1: a YSF DG-ID or a colour code
// left there is not taken for it): via the repeater or hotspot of the D-STAR settings (RPT1 its callsign + module,
// RPT2 + G), else simplex (DIRECT). Bits 1 - 6: which repeater (#592), 0 the D-STAR settings', else that number of the
// codeplug's D-STAR repeater list (dstar_lists.h; one not there: the settings')
#define CODEPLUG_DSTAR_TAG 0xB1
static inline bool codeplug_dstar_via_repeater(const codeplug_channel_t *channel)
{
    return (channel->unused2 == CODEPLUG_DSTAR_TAG) && (channel->tx_colour & 1);
}
static inline int codeplug_dstar_repeater(const codeplug_channel_t *channel)
{
    return (channel->unused2 == CODEPLUG_DSTAR_TAG) ? ((channel->tx_colour >> 1) & 0x3F) : 0;
}
static inline void codeplug_set_dstar_via_repeater(codeplug_channel_t *channel, bool on)
{
    uint8_t repeater = (channel->unused2 == CODEPLUG_DSTAR_TAG) ? (uint8_t)(channel->tx_colour & 0x7E) : 0;

    channel->tx_colour = (uint8_t)(repeater | (on ? 1 : 0));
    channel->unused2 = CODEPLUG_DSTAR_TAG;
}

typedef struct {
    char name[CODEPLUG_NAME_LENGTH];
    uint16_t channels[CODEPLUG_ZONE_CHANNELS]; // channel numbers (1 ..), 0 after the last one
    int channel_count;                         // not in the codeplug
    int index;                                 // place in the zone list; -1: the virtual "all channels" zone
} codeplug_zone_t;

void codeplug_init(void); // reads the zone and channel use tables

void codeplug_name_to_string(const char *name, char *out, int length); // 0xFF filled name, out: length + 1 chars
uint32_t codeplug_bcd_to_int(uint32_t bcd);

void codeplug_get_radio_name(char *out); // 9 chars

// M17, YSF, D-STAR and APRS send the radio name as the station's callsign: one with no letter or digit (erased,
// blank) is none, and they do not transmit
static inline bool codeplug_name_is_callsign(const char *name)
{
    for (; *name; name++) {
        char c = (char)(*name | 0x20);
        if (((*name >= '0') && (*name <= '9')) || ((c >= 'a') && (c <= 'z'))) {
            return true;
        }
    }
    return false;
}
uint32_t codeplug_get_dmr_id(void);
bool codeplug_set_dmr_id(uint32_t id);

int codeplug_zone_count(void); // the zones of the codeplug, then "all channels"
bool codeplug_get_zone(int number, codeplug_zone_t *zone);
// Append a channel to a zone of the list (its displayed number, as codeplug_get_zone()). False: "all channels",
// a full or invalid zone, the channel already there / not in use, or a flash error. Never reorders: the last-used
// positions of the zone keep meaning the same thing.
bool codeplug_add_channel_to_zone(int zone_number, int channel);

// The channel last used in a zone: its position in the zone (0 ..); in "all channels" (index -1) its number (1 ..)
int codeplug_get_last_used_channel(int zone_index);
// The channel shown in a zone (its position; the "all channels" zone, index -1: the channel number), kept in RAM and
// written to the codeplug's last used table at power off, as the stock firmware: the radio comes back to it
void codeplug_set_last_used_channel(int zone_index, int value);

int codeplug_channel_count(void);
bool codeplug_channel_in_use(int number);
// As it is in the codeplug (the channel screen's changes with the keys are its own, never written: channel_screen.c)
bool codeplug_get_channel(int number, codeplug_channel_t *channel);

// ---- Contacts, DTMF contacts, RX group lists ----
// Contacts (1 - 1024) in the flash part, their numbers and call types kept in RAM for the lists and the lookups;
// DTMF contacts (1 - 63) in the EEPROM part; RX group lists (1 - 76) of up to 32 contact numbers.

#define CODEPLUG_CONTACTS_MIN      1
#define CODEPLUG_CONTACTS_MAX      1024
#define CODEPLUG_DTMF_CONTACTS_MAX 63
#define CODEPLUG_DTMF_CODE_LENGTH  16
#define CODEPLUG_RX_GROUPS_MAX     76
#define CODEPLUG_RX_GROUP_CONTACTS 64 // 32 in the list's record, 32 more in a custom data block (#525)
#define CODEPLUG_RX_GROUP_STORED   32 // in the list's record of the codeplug
#define CODEPLUG_CONTACT_ID_MIN    1
#define CODEPLUG_CONTACT_ID_MAX    0xFFFFFF // 16777215, also the number of the all call
#define CODEPLUG_CONTACT_ID_DIGITS 8

typedef enum {
    CODEPLUG_CALL_GROUP = 0,
    CODEPLUG_CALL_PRIVATE = 1,
    CODEPLUG_CALL_ALL = 2,
    CODEPLUG_CALL_TYPES
} codeplug_call_type_t;

// ts_override of a contact: bit 0 set: none, else bit 1 is the timeslot - 1
#define CODEPLUG_CONTACT_NO_TS_OVERRIDE 0x01
#define CODEPLUG_CONTACT_TS2            0x02

// A contact as stored (24 bytes), then its number
typedef struct {
    char name[CODEPLUG_NAME_LENGTH]; // 0xFF filled
    uint32_t id;                     // talk group or DMR ID once read (byte swapped BCD in the flash)
    uint8_t call_type;               // codeplug_call_type_t; 0xFF: free
    uint8_t rx_tone;
    uint8_t ring_style;
    uint8_t ts_override;
    int index; // 1 .. CODEPLUG_CONTACTS_MAX; not in the codeplug
} codeplug_contact_t;

typedef struct {
    char name[CODEPLUG_NAME_LENGTH];
    uint8_t code[CODEPLUG_DTMF_CODE_LENGTH]; // 0 - 15: "0123456789ABCD*#", 0xFF after the last one
} codeplug_dtmf_contact_t;

typedef struct {
    char name[CODEPLUG_NAME_LENGTH];
    uint16_t contacts[CODEPLUG_RX_GROUP_CONTACTS]; // contact numbers, 0 after the last one
    int contact_count;                             // not in the codeplug
} codeplug_rx_group_t;

void codeplug_contacts_init(void); // reads the contact numbers and types (codeplug_init() calls it)

int codeplug_contact_count(int call_type);            // of a codeplug_call_type_t; -1: all
int codeplug_contact_at(int position, int call_type); // number of the position-th (0 ..) contact of a type; 0: none
bool codeplug_get_contact(int index, codeplug_contact_t *contact);
// The contact with this number and call type (all call: any type); timeslot 1 / 2: the one with that override if
// there is one, 0: the first one. Returns its index, 0: none
int codeplug_contact_find(uint32_t id, int call_type, int timeslot);
int codeplug_contact_timeslot(const codeplug_contact_t *contact); // its override: 1, 2; 0: none
// Another contact than except_index with the same number, call type and timeslot override (a duplicate: the same
// number may be there three times, without override, for TS1 and for TS2); 0: none
int codeplug_contact_find_same(const codeplug_contact_t *contact, int except_index);
int codeplug_contact_free_index(void); // 0: the list is full
bool codeplug_save_contact(int index, const codeplug_contact_t *contact);
bool codeplug_delete_contact(int index);
bool codeplug_contact_in_rx_group(int index); // used by an RX group list (then it can't be deleted)

int codeplug_dtmf_contact_count(void);
bool codeplug_get_dtmf_contact(int position, codeplug_dtmf_contact_t *contact); // position 0 .. count - 1

// The DTMF timing of the signalling settings (codeplugGetSignallingDTMFDurations()), 100 ms units but the rate
typedef struct {
    uint8_t first_digit_delay;
    uint8_t first_duration; // added to the first digit
    uint8_t other_duration; // added to * and #
    uint8_t rate;           // digits a second, 1 .. 10
    uint8_t tail;           // after the last one (libreDMR_Tail)
} codeplug_dtmf_durations_t;

void codeplug_get_dtmf_durations(codeplug_dtmf_durations_t *durations);

bool codeplug_get_rx_group(int number, codeplug_rx_group_t *group); // number 1 .. CODEPLUG_RX_GROUPS_MAX
bool codeplug_save_rx_group(int number, const codeplug_rx_group_t *group); // an RX group list in use: its contacts
bool codeplug_rx_group_in_use(int number);
bool codeplug_rx_group_name(int number, char name[CODEPLUG_NAME_LENGTH]); // false: not in use
int codeplug_rx_group_count(int number);                                  // its contacts; 0: not in use
int codeplug_rx_group_contact(int number, int position); // its contact number at position 0 ..; 0: none (one read,
                                                         // no list on the stack: the radio task's is small)

// The APRS configurations of the CPS (codeplugAPRS_Config_t, 64 bytes, up to 8 from 0x1588 of the EEPROM part); a
// channel's aprs_config_index (1 ..) names one. Position fixed point 24 bits: sign bit 23, degrees 22:15, 1/10000 below
#define CODEPLUG_APRS_CONFIGS_MAX 8

typedef struct {
    char name[6];
    uint8_t ssid;
} codeplug_aprs_path_t;

typedef struct {
    char name[8];
    uint8_t sender_ssid;
    uint8_t latitude[3];
    uint8_t longitude[3];
    codeplug_aprs_path_t paths[2];
    uint8_t icon_table; // 0: '/', else '\'
    uint8_t icon_index; // the symbol - '!'
    char comment[24];
    uint8_t beacon_freq[4]; // the frequency the beacon is sent on (OpenGD77's "Transmit frequency", the CPS's "Frec
                            // TX"): 10 Hz units, little endian, 0: the channel's (an FM channel); not used in PTT mode
    uint8_t reserved[2];
    uint8_t flags;      // bit 0: 300 baud, bit 1: the fixed position above, bit 2: transmit QSY, bit 3: monitor (the
                        // speaker on during the beacon, not used), 7:4 the position ambiguity (as the CPS has them)
    uint8_t magic[2];   // little endian APRS magic version
} codeplug_aprs_config_t;

bool codeplug_get_aprs_config(int index, codeplug_aprs_config_t *config); // index 1 .. CODEPLUG_APRS_CONFIGS_MAX

// Writing channels and the two VFOs back to the codeplug (OpenDM32 codeplug.c
// codeplugChannelSaveDataForIndex(), codeplugGetVFO_ChannelData(), codeplugSetVFO_ChannelData()). The channels are
// given as codeplug_get_channel() reads them (frequencies in 10 Hz, tones as numbers); they are stored in the codeplug
// format (BCD).

#define CODEPLUG_VFO_A 0
#define CODEPLUG_VFO_B 1

// An existing channel (1 ..); the channels in use table is not changed
bool codeplug_write_channel(int number, const codeplug_channel_t *channel);

// A new channel in the first free number, marked in use (not added to a zone); its number, 0: none free / error
int codeplug_write_new_channel(const codeplug_channel_t *channel);

// The VFOs are stored as channels after the "EEPROM" channels. A VFO out of the bands is read as 144 MHz FM (the main
// firmware's settingsVFOSanityCheck()).
bool codeplug_read_vfo(int vfo, codeplug_channel_t *channel);
bool codeplug_write_vfo(int vfo, const codeplug_channel_t *channel);

// The power (libre_dmr_power: 1 - 10) into every channel in use and both VFOs; the channel count, -1: error
int codeplug_set_all_power(uint8_t power);

// The frequency (10 Hz) is in one of the bands of the radio (RADIO_HARDWARE_FREQUENCY_BANDS of the main firmware)
bool codeplug_frequency_is_valid(uint32_t frequency);

// ... and the radio may transmit there (not in the receive only aviation band, 108 - 137 MHz)
bool codeplug_frequency_can_transmit(uint32_t frequency);

#endif
