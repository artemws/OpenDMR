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

#ifndef DM32_CUSTOM_DATA_H
#define DM32_CUSTOM_DATA_H

#include <stdbool.h>
#include <stdint.h>

// The OpenGD77 custom data of the codeplug (the CPS writes it): "OpenGD77" and 4 bytes at the start of the flash part
// of the codeplug, then blocks of a header (type, length) and the data; an empty block has the type and length
// 0xFFFFFFFF.
#define CUSTOM_DATA_TYPE_BOOT_IMAGE    1 // boot_screen.c: palette + 240 x 320 x 4 bit
#define CUSTOM_DATA_TYPE_BEEP          2 // sound.c: the boot melody, (note, length) byte pairs ended by a 0 length
#define CUSTOM_DATA_TYPE_SATELLITE_TLE 3 // satellite.c
#define CUSTOM_DATA_TYPE_THEME_DAY     4 // OpenGD77's
#define CUSTOM_DATA_TYPE_THEME_NIGHT   5

// The blocks of this firmware ("DT" n)
#define CUSTOM_DATA_TYPE_TX_TONES        0x44540001 // sound.c
#define CUSTOM_DATA_TYPE_KEYMAP          0x44540002 // keymap.c
#define CUSTOM_DATA_TYPE_FM_STATE        0x44540003 // fm_radio.c
#define CUSTOM_DATA_TYPE_LANGUAGE_NUMBER 0x44540004 // language.c: before the language files, the language's number
#define CUSTOM_DATA_TYPE_SKIP_LIST       0x44540005 // scan.c: VFO frequencies skipped for good
#define CUSTOM_DATA_TYPE_NXDN_ID         0x44540006 // nxdn_id.c
#define CUSTOM_DATA_TYPE_THEMES          0x44540007 // theme.c: the user's themes
#define CUSTOM_DATA_TYPE_LANGUAGE        0x44540008 // language.c: the language code
#define CUSTOM_DATA_TYPE_P25_LOCKOUTS    0x44540009 // p25_lockouts.c: the talk groups locked out for good
#define CUSTOM_DATA_TYPE_DSTAR           0x4454000A // dstar_radio.c: the D-STAR settings (dstar_radio.h)
                                                    // 0x4454000B, 0x4454000C: taken by test builds (#139, not merged)
#define CUSTOM_DATA_TYPE_USER_TONES      0x4454000D // sound.c: the user's tones (boot, talk permit, low battery)
#define CUSTOM_DATA_TYPE_DSTAR_REPEATERS 0x4454000E // dstar_lists.c: the repeaters of the channels (#592)
#define CUSTOM_DATA_TYPE_DSTAR_CONTACTS  0x4454000F // dstar_lists.c: the contacts to pick YOUR from (#524)
#define CUSTOM_DATA_TYPE_RX_GROUP_MORE   0x44540010 // codeplug.c: TG list places 33 .. 64 (#525)
#define CUSTOM_DATA_TYPE_DMR_KEYS        0x44540011 // dmr_ep_glue.c: the DMR Enhanced Privacy keys (dmr_ep_glue.h)
#define CUSTOM_DATA_TYPE_MENU_PLACES     0x4D454E55 // list.c ("MENU")

uint32_t custom_data_find(uint32_t type, uint32_t *length);                  // the data address in the window; 0: none
bool custom_data_read(uint32_t type, uint8_t *data, uint32_t length);        // the block must have that length
bool custom_data_write(uint32_t type, const uint8_t *data, uint32_t length); // a block keeps its size; data NULL:
                                                                             // its bytes 0xFF

#endif
