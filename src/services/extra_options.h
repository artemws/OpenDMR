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

#ifndef DM32_EXTRA_OPTIONS_H
#define DM32_EXTRA_OPTIONS_H

#include <stdbool.h>
#include <stdint.h>

// Options of ours that the OpenGD77 settings have no room for, in a block of our own after them (extra_options.c)
#define EXTRA_OPTION_HIDE_CALLER_PLACE (1UL << 0) // the DMR caller panel without the city and state (qso_panel.c)
// bit 1: the receive log (rx_log.h, a test firmware: 0.4.1-debug): set on radios that ran it, so not reused; it was
// also the low bit of the APRS "Send via" (aprs_via below) until 0.10.3
#define EXTRA_OPTION_HIDE_RECENT_CALLERS (1UL << 2) // the channel screen's last two callers (off: shown); until 0.10.3
                                                    // shared with the APRS "Send via" (both: hidden callers)
#define EXTRA_OPTION_AUTO_TIMEZONE       (1UL << 3)
#define EXTRA_OPTION_HIDE_FREQUENCY      (1UL << 4) // channels' RX / TX frequencies hidden everywhere (off: shown)
// bit 5: P25 trunk following on RX-only P25 channels (develop only, never released): now a channel's own setting
// (codeplug_channel_p25_trunk()); radios that ran it may have it set, so not reused
#define EXTRA_OPTION_HIDE_FREQUENCY_DW   (1UL << 6) // hidden in dual watch only (bit 4 clear; #252)
#define EXTRA_OPTION_NO_P25_ID_LOOKUP    (1UL << 7) // P25 callers shown by their ID only, not looked up in the DMR IDs
                                                    // and contacts (#126; off: looked up, amateur P25 uses DMR IDs)
#define EXTRA_OPTION_STYLE_CLASSIC       (1UL << 8) // the display style (#368): classic, the controls as up to 0.11 (the
                                                    // S meter in two-colour segments); off: colour (widgets_classic())
#define EXTRA_OPTION_STANDBY_LED         (1UL << 9) // the green LED flashes while idle (#415; off: dark)
#define EXTRA_OPTION_YSF_GPS             (1UL << 10) // our position in YSF calls/beacons (DN; APRS must be on too)
#define EXTRA_OPTION_APRS_DENOISE_OFF    (1UL << 11) // APRS channels' FM straight from the baseband, its noise as it is
                                                    // (aprs_radio.c; off: through the CPU, the noise reduced)
#define EXTRA_OPTION_AUTOLOCK_PTT_FREE   (1UL << 12) // the auto lock takes the keypad only (#442; off: the PTT too, as
                                                    // the main firmware)
#define EXTRA_OPTION_SCAN_STOPS          (1UL << 13) // the VFO scan stops on a signal (the scan page's menu; off: it
                                                    // sweeps on, the cursor picks one)
#define EXTRA_OPTION_APRS_SOUND_OFF      (1UL << 14) // the speaker silent on the channels that receive APRS, the packets
                                                    // still decoded (#542; radio_rx.c; off: they play as FM)
#define EXTRA_OPTION_APRS_POPUP_PAGE     (1UL << 15) // an APRS station heard opens its page over the home screens
                                                    // (#472; aprs_station.c; off: the banner)
#define EXTRA_OPTION_APRS_EVERY_BEACON   (1UL << 27) // each beacon heard shown (#472; off: a station again only
                                                    // after APRS_HEARD_QUIET_MS)
#define EXTRA_OPTION_SSTV_BEEP_OFF       (1UL << 28) // no beep when an SSTV image is in (#662; off: the message beep)
#define EXTRA_OPTION_SHOW_CHANNEL_DIST   (1UL << 29) // the channel screen: the distance to the channel (#675)
#define EXTRA_OPTION_OWN_POSITION        (1UL << 31) // the own GPS position in degrees, minutes and seconds on the
                                                    // home screens and the transmit screen (#681; off: hidden)

// Bits 16 - 23: the scan's signal threshold (scan.c), minus dBm; 0: none (the block has no byte left for it)
#define EXTRA_OPTIONS_SCAN_THRESHOLD_SHIFT 16
#define EXTRA_OPTIONS_SCAN_THRESHOLD_MASK  (0xFFUL << EXTRA_OPTIONS_SCAN_THRESHOLD_SHIFT)
// Bits 24 - 26: the map of the position QR codes (qr_screen.c), QR_MAP_x; another value: QR_MAP_GEO
#define EXTRA_OPTIONS_QR_MAP_SHIFT 24
#define EXTRA_OPTIONS_QR_MAP_MASK  (0x7UL << EXTRA_OPTIONS_QR_MAP_SHIFT)
#define QR_MAP_GEO    0u // geo: (Android: any map app, offline too)
#define QR_MAP_APPLE  1u // Apple Maps (iPhone)
#define QR_MAP_GOOGLE 2u // Google Maps
#define QR_MAP_AMAP   3u // Amap (China; it converts the WGS-84 position itself)
#define QR_MAP_OSM    4u // OpenStreetMap
#define QR_MAPS       5u
// Bit 30: the menu font size (extra_options_font_size()): Normal or Large. Lists of menus then show fewer,
// taller rows (list_view.c list_view_rows_shown())
#define EXTRA_OPTION_FONT_SIZE_SHIFT     30
#define EXTRA_OPTION_FONT_SIZE_MASK      (1UL << EXTRA_OPTION_FONT_SIZE_SHIFT)
#define EXTRA_OPTION_FONT_SIZE_NORMAL    0u
#define EXTRA_OPTION_FONT_SIZE_LARGE     1u
#define EXTRA_OPTIONS_FONT_SIZES         2

#define EXTRA_OPTIONS_SAT_ELEVATION_MAX 89 // 90 degrees is the highest possible pass

// APRS "Send via" (aprs_via in the block). BOTH: AFSK and DMR (as before YSF came); ALL: AFSK, DMR and YSF, each
// where the selected channel can take it (DMR LRRP on a DMR channel, the YSF position burst on a YSF channel).
#define APRS_VIA_AFSK 0u
#define APRS_VIA_DMR  1u
#define APRS_VIA_BOTH 2u
#define APRS_VIA_YSF  3u
#define APRS_VIA_ALL  4u

// Destination for APRS positions sent over DMR (LRRP to the APRS gateway). Stored in our own flash block, not in
// settings_t, so the OpenGD77 CPS layout stays untouched. 222999 (the Italian gateway) is the default; the APRS
// options menu, the Dg cable command and tools/debug/radio.py change it (BrandMeister's common gateway is 5057).
#define APRS_DMR_GATEWAY_DEFAULT 222999u // 0x036717

// The block as stored (extra_options.c), for a copy changed and put back whole (menus.c: two bits, one flash write)
typedef struct {
    uint32_t magic;
    uint32_t bits;
    uint8_t theme;           // 0xFF: none chosen (a block written before it)
    uint8_t aprs_gateway[3]; // 24 bit DMR ID, big endian; 0 / 0xFFFFFF: use the default
    uint8_t sms_format;      // the DMR text messages' format (dmr_sms.h); another value (a block before it): Motorola
    uint8_t aprs_via;        // APRS_VIA_x; 0xFF (a block before it): taken once from bits 1..2 (extra_options_load())
    uint8_t sat_elevation;   // the satellite list's filter (#438): degrees + 1; 0 / above 90 (a block before it): 20
    uint8_t p25_hang;        // P25 trunking's voice channel hang (#498): its step + 1; 0 / 0xFF (a block before it): 0
} extra_options_block_t;

void extra_options_load(void); // after flash_init()
void extra_options_get_block(extra_options_block_t *copy);
void extra_options_set_block(const extra_options_block_t *copy); // saved at once when it differs
bool extra_option(uint32_t bit);
void extra_option_set(uint32_t bit, bool on); // saved at once
int extra_options_scan_threshold(void);            // dBm; 0: none
void extra_options_set_scan_threshold(int dbm);     // saved at once when it differs
uint8_t extra_options_qr_map(void);                 // QR_MAP_x
void extra_options_set_qr_map(uint8_t map);         // saved at once when it differs
uint8_t extra_options_theme(void);          // the theme chosen (display.c); 0xFF: none yet
void extra_options_set_theme(uint8_t theme); // saved at once
uint8_t extra_options_sms_format(void);                    // DMR text messages sent: dmr_sms.h DMR_SMS_xxx
void extra_options_set_sms_format(uint8_t format);        // saved at once
uint8_t extra_options_aprs_via(void);                     // APRS_VIA_AFSK / DMR / BOTH / YSF / ALL
void extra_options_set_aprs_via(uint8_t via);             // saved at once
uint32_t extra_options_aprs_dmr_gateway(void);            // 24 bit DMR ID, default when unset
void extra_options_set_aprs_dmr_gateway(uint32_t id);     // saved at once
uint8_t extra_options_sat_elevation(void);                // degrees: the satellite list's # filter, passes above it
void extra_options_set_sat_elevation(uint8_t degrees);    // saved at once; at most EXTRA_OPTIONS_SAT_ELEVATION_MAX
// P25 trunk following: how long the radio stays on the voice channel after a call (a reply there followed), the
// steps 0.4 (as before, the default), 1, 2, 3, 5, 10 s
#define EXTRA_OPTIONS_P25_HANGS 6
uint8_t extra_options_p25_hang(void);                     // its step, 0 .. EXTRA_OPTIONS_P25_HANGS - 1
void extra_options_set_p25_hang(uint8_t step);            // saved at once
uint32_t extra_options_p25_hang_ms(void);                 // the step's time
uint8_t extra_options_font_size(void);                    // EXTRA_OPTION_FONT_SIZE_x: the menus' font size
void extra_options_set_font_size(uint8_t size);           // saved at once; at most EXTRA_OPTION_FONT_SIZE_LARGE
void extra_options_keep_block(uint32_t sector_address, uint8_t *sector); // a CPS sector write keeps the block

#endif
