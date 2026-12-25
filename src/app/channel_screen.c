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
 * OpenDMR, screen: the channel screen of the main firmware (uiChannelMode.c drawChannelScreen(),
 * docs/ui-design.md 5.1): status bar, channel panel (zone and position, name, frequency, the TG or contact, or the
 * tone), S meter, bottom bar (mode, power, bandwidth). The rotary or UP / DOWN change the channel, the digits and the
 * left key go to a channel number of the zone, the left key opens the menu, the right key the VFO, the PTT transmits
 * (tx_screen.c). The shortcuts are the ones of keymap.c (OpenGD77: LEFT / RIGHT the TG or the squelch, SK2 + UP / DOWN
 * the zone, # the number entry, * the timeslot ...). The channel shown is the one the radio receives (radio.c), with
 * the timeslot and TG of tx_target.c. The squelch, power, mode, bandwidth, timeslot and TG changed here with the keys
 * are for now: never written, gone with another channel, the VFO, the channel details or power off (temp); only the
 * channel details change the channel. The screen doesn't tune the radio: it gives its channel (radio_channel()) when
 * the UI task asks, after each event (ui_tune()), also while screens without their own channel (the menus) are over it.
 */

#include <math.h>
#include <stdio.h>
#include <string.h>
#include "widgets.h"
#include "icons.h"
#include "codeplug_text.h"
#include "settings.h"
#include "extra_options.h"
#include "position.h"
#include "codeplug.h"
#include "battery.h"
#include "datetime.h"
#include "channel_screen.h"
#include "tones.h"
#include "menus.h"
#include "channel_actions.h"
#include "channel_details.h"
#include "channel_grid.h"
#include "vfo_screen.h"
#include "lockouts.h"
#include "group_pick.h"
#include "lock_screen.h"
#include "radio.h"
#include "tx_screen.h"
#include "sound.h"
#include "dmr.h"
#include "frame_values.h"
#include "last_heard.h"
#include "last_heard_format.h"
#include "systime.h"
#include "scan.h"
#include "dual_watch.h"
#include "qso_panel.h"
#include "cli.h"
#include "util.h"
#include "keymap.h"
#include "quick_keys.h"
#include "tx_target.h"
#include "number_entry.h"
#include "ysf_hash.h"
#include "fm_radio.h"
#include "contacts.h"
#include "aprs.h"
#include "scan_zones.h"
#include "dstar_your.h"
#include "dstar_radio.h"

#define S_METER_Y 250 // the compact one over the bottom bar, as on the VFO screen

#define POWER_LEVEL_MAX      8 // 10 W; 9 is the user power ("+W-")
#define POWER_USER           9
#define SQUELCH_MIN          1 // codeplug sql: 0 the band default, 1 .. 21: 0 .. 100 %
#define SQUELCH_MAX          21
#define SQUELCH_PERCENT_STEP 5
#define FLAG2_TIMESLOT_2     0x40
#define FLAG4_BANDWIDTH_25K  0x02
#define FLAG4_RX_ONLY        0x04 // services/radio_internal.h
#define FLAG1_FORCE_DMO      0x04 // libre_dmr_flag1
#define SIDE_KEYS            (UI_MODIFIER_SK1 | UI_MODIFIER_SK2)

// What is shown, for dm32dbg.py
volatile int channel_screen_zone = 0;
volatile int channel_screen_channel = 0;

static codeplug_zone_t zone;        // 176 bytes: not on the stack
static codeplug_channel_t channel;  // the channel shown; the channel details change it (channel_screen_edit())
static bool has_channel = false;    // a channel at the position (else none: the receiver off)
static codeplug_channel_t radio_ch; // the channel for the radio: reversed, the timeslot and TG of tx_target.c
static tx_target_t target;          // its TG (DMR)
static int zone_number = 0;
static bool zone_changed = false; // a channel was added to the zone from a menu: read it again on entry
static int position = 0;
static bool green_down = false; // the left / right key went down on this screen: a release from a list isn't ours
static bool red_down = false;
static bool reversed = false;      // RX and TX frequencies swapped (reverse repeater)
static int direct_channel = 0;     // a channel number being typed
static last_heard_entry_t recent_entry; // 80 bytes: not on the UI task stack
static char recent_name[CHANNEL_PANEL_RECENT][LAST_HEARD_TEXT_SIZE];
static char recent_detail[CHANNEL_PANEL_RECENT][16];
static char recent_when[CHANNEL_PANEL_RECENT][16];
static uint32_t recent_frame; // the frame they were read for (ui_frame())
static bool recent_valid = false;
static uint8_t recent_found;

// The squelch, power, mode, bandwidth, DG-ID and TG list (#460) changed with the keys on this screen: the channel's for
// now, never written (only the channel details write a channel). Gone with another channel, the VFO, the channel
// details or power off, as the TG and timeslot picked here (tx_target_channel_forget()).
#define TEMP_SQL   0x01
#define TEMP_POWER 0x02
#define TEMP_MODE  0x04
#define TEMP_WIDE  0x08
#define TEMP_DGID  0x10
#define TEMP_GROUP 0x20
static struct {
    int number; // the channel they belong to; 0: none
    uint8_t what; // TEMP_x
    uint8_t sql;
    uint8_t power;
    uint8_t mode;
    bool wide;
    uint8_t dgid;
    uint8_t group; // rx_group_list
} temp;

/* The scan (scan.c; uiChannelMode.c scanSearchForNextChannel()): the zone's channels in turn, skipping the ones
   marked (zone skip, or all-channels skip in the all channels zone) and the ones skipped with * (scan_skipped_channels,
   until cleared in the quick menu or power off) */

#define FLAG4_ZONE_SKIP     0x20
#define FLAG4_ALL_SKIP      0x10

static scan_t scan = {.swallow_key = UI_KEY_COUNT};

/* The priority channel (#548, Radio options; scan_zones.c): a scan of a zone that has it steps there every
   PRIORITY_EVERY_MS between two channels (as the scanners' priority), then on to the channel it would have gone to.
   A signal there pauses the scan as anywhere. While the scan stands on another one's signal it is not looked at */
#define PRIORITY_EVERY_MS 2000

static int priority_at = -1;   // its position in the zone; -1: none (not set, not in this zone)
static int priority_back = -1; // on it for a look: where the scan goes after
static uint32_t priority_ms;   // last looked at

static int zone_size(void)
{
    return (zone.index >= 0) ? zone.channel_count : codeplug_channel_count();
}

// The channel number at a position of the zone (all channels: the position-th channel in use), 0: none
static int zone_channel(int at)
{
    if (zone.index >= 0) {
        return ((at >= 0) && (at < zone.channel_count)) ? zone.channels[at] : 0;
    }
    for (int number = CODEPLUG_CHANNELS_MIN; number <= CODEPLUG_CHANNELS_MAX; number++) {
        if (codeplug_channel_in_use(number) && (at-- == 0)) {
            return number;
        }
    }
    return 0;
}

// Where the last used channel of the zone is
static int zone_start_position(void)
{
    int last = codeplug_get_last_used_channel(zone.index);

    if (zone.index >= 0) {
        return (last < zone.channel_count) ? last : 0;
    }

    int at = 0;

    for (int number = CODEPLUG_CHANNELS_MIN; number < last; number++) {
        at += codeplug_channel_in_use(number) ? 1 : 0;
    }
    return at;
}

/* Distance sort (quick menu; uiChannelMode.c initSortedChannels()): a zone's channels by their distance from the
   location of the settings, the ones without a location (their "use location" flag, a place set) after, in their
   order. Not the "all channels" zone. */

#define BIT_SORT_DISTANCE    (1UL << 20) // settings.bitfield_options: BIT_SORT_CHANNEL_DISTANCE
#define FLAG1_USE_LOCATION   0x08
#define LOCATION_UNSET       0x7F000000UL
#define NO_LOCATION_DISTANCE 500000 // 0.1 km: further than anything

static double fixed24_degrees(uint8_t b0, uint8_t b1, uint8_t b2) // the channel's: sign 23, degrees 22:15, 1/10000
{
    uint32_t f = b0 | ((uint32_t)b1 << 8) | ((uint32_t)b2 << 16);
    double value = ((f & 0x7FFFFF) >> 15) + ((f & 0x7FFF) / 10000.0);

    return (f & 0x800000) ? -value : value;
}

static double fixed32_degrees(uint32_t f) // the settings': sign 31, degrees 30:23, 1/100000
{
    double value = ((f & 0x7FFFFFFF) >> 23) + ((f & 0x7FFFFF) / 100000.0);

    return (f & 0x80000000) ? -value : value;
}

// distanceToLocation() in 0.1 km
static int32_t channel_distance(int number, int order)
{
    codeplug_channel_t c;

    if (codeplug_get_channel(number, &c) && (c.libre_dmr_flag1 & FLAG1_USE_LOCATION)) {
        uint32_t lat = c.location_lat0 | ((uint32_t)c.location_lat1 << 8) | ((uint32_t)c.location_lat2 << 16);
        uint32_t lon = c.location_lon0 | ((uint32_t)c.location_lon1 << 8) | ((uint32_t)c.location_lon2 << 16);

        if ((lat != 0) && (lon != 0)) {
            const double rad = 0.017453292519943295;
            double lat1 = fixed32_degrees(settings.location_lat) * rad;
            double lat2 = fixed24_degrees(c.location_lat0, c.location_lat1, c.location_lat2) * rad;
            double dlon = (fixed24_degrees(c.location_lon0, c.location_lon1, c.location_lon2) -
                           fixed32_degrees(settings.location_lon)) * rad;
            double x = acos(CLAMP((sin(lat1) * sin(lat2)) + (cos(lat1) * cos(lat2) * cos(dlon)), -1.0, 1.0));

            return (int32_t)(x * 6371.0 * 10.0);
        }
    }
    return NO_LOCATION_DISTANCE + order;
}

// The channel's location (sign 23, degrees 22:15, 1/10000 in 14:0) in 1/100000 degree
static int32_t fixed24_e5(uint8_t b0, uint8_t b1, uint8_t b2)
{
    uint32_t f = b0 | ((uint32_t)b1 << 8) | ((uint32_t)b2 << 16);
    int32_t value = (int32_t)(((f & 0x7FFFFF) >> 15) * 100000UL + ((f & 0x7FFF) * 10UL));

    return (f & 0x800000) ? -value : value;
}

// "12.3km NE": the channel's location from ours (position.c, as the callers'); false: either not known
static bool format_channel_distance(const codeplug_channel_t *c, char *out, size_t size)
{
    uint32_t lat = c->location_lat0 | ((uint32_t)c->location_lat1 << 8) | ((uint32_t)c->location_lat2 << 16);
    uint32_t lon = c->location_lon0 | ((uint32_t)c->location_lon1 << 8) | ((uint32_t)c->location_lon2 << 16);
    uint32_t metres;
    uint16_t bearing;
    char distance[12];

    if (!(c->libre_dmr_flag1 & FLAG1_USE_LOCATION) || (lat == 0) || (lon == 0) ||
        !position_from_own(fixed24_e5(c->location_lat0, c->location_lat1, c->location_lat2),
                           fixed24_e5(c->location_lon0, c->location_lon1, c->location_lon2), &metres, &bearing)) {
        return false;
    }
    position_format_metres(distance, sizeof(distance), metres, true);
    snprintf(out, size, "%s %s", distance, position_direction(bearing));
    return true;
}

static void sort_by_distance(void)
{
    static int32_t distances[CODEPLUG_ZONE_CHANNELS];

    if (!(settings.bitfield_options & BIT_SORT_DISTANCE) || (settings.location_lat == LOCATION_UNSET) ||
        (zone.index < 0)) {
        return;
    }
    for (int i = 0; i < zone.channel_count; i++) {
        distances[i] = channel_distance(zone.channels[i], i);
    }
    for (int i = 1; i < zone.channel_count; i++) { // insertion sort: stable, 80 at most
        int32_t d = distances[i];
        uint16_t n = zone.channels[i];
        int j = i;

        for (; (j > 0) && (distances[j - 1] > d); j--) {
            distances[j] = distances[j - 1];
            zone.channels[j] = zone.channels[j - 1];
        }
        distances[j] = d;
        zone.channels[j] = n;
    }
}

static void select_zone(int number)
{
    int count = codeplug_zone_count();
    int start;

    zone_number = ((number % count) + count) % count;
    codeplug_get_zone(zone_number, &zone);
    position = zone_start_position();
    start = zone_channel(position);
    sort_by_distance();
    for (int i = 0; (zone.index >= 0) && (i < zone.channel_count); i++) {
        if (zone.channels[i] == start) {
            position = i; // the same channel, at its place in the sorted zone
            break;
        }
    }
    channel_screen_zone = zone_number;
}

// The channel for the radio, from the channel shown (radio_ch, and target): reversed (DMR: direct, as the main
// firmware), the timeslot and TG of tx_target.c. radio_channel() gives it to the UI task
static void compute_radio_channel(void)
{
    if (!has_channel) {
        memset(&radio_ch, 0, sizeof(radio_ch));
        memset(&target, 0, sizeof(target));
        return;
    }
    memcpy(&radio_ch, &channel, sizeof(radio_ch));
    if (reversed) {
        radio_ch.rx_freq = channel.tx_freq;
        radio_ch.tx_freq = channel.rx_freq;
        radio_ch.libre_dmr_flag1 |= FLAG1_FORCE_DMO;
    } else if (channel_actions_talkaround()) {
        radio_ch.tx_freq = channel.rx_freq; // talkaround (quick menu): direct on the repeater's output
        radio_ch.libre_dmr_flag1 |= FLAG1_FORCE_DMO;
    }
    tx_target_apply(&radio_ch, &target);
}

// The channel of the screen (ui_screen_t.channel): asked after each event, the same again changes nothing there
static const codeplug_channel_t *radio_channel(void)
{
    compute_radio_channel();

    const codeplug_channel_t *shown = has_channel ? &radio_ch : NULL;

    lockouts_home_channel(shown);
    return shown;
}

void channel_screen_forget_changes(void)
{
    temp.number = 0;
    temp.what = 0;
    tx_target_channel_forget();
}

void channel_screen_forget_power(void)
{
    temp.what &= (uint8_t)~TEMP_POWER;
}

// A change made with the keys, kept for this channel (temp)
static void keep(uint8_t what)
{
    temp.number = channel_screen_channel;
    temp.what |= what;
    temp.sql = channel.sql;
    temp.power = channel.libre_dmr_power;
    temp.mode = channel.mode;
    temp.wide = ((channel.flag4 & FLAG4_BANDWIDTH_25K) != 0);
    temp.dgid = codeplug_ysf_dgid(&channel);
    temp.group = channel.rx_group_list;
}

// The channel at the position read again (it may have been edited), with the changes made here for it (temp); another
// channel: they are gone
static void load(void)
{
    int number = zone_channel(position);

    channel_screen_channel = number;
    // where the zone is: the channel shown again after power on (written at power off; not the scan's steps)
    if ((number != 0) && !scan.active) {
        codeplug_set_last_used_channel(zone.index, (zone.index >= 0) ? position : number);
    }
    has_channel = (number != 0) && codeplug_get_channel(number, &channel);
    if (!has_channel) {
        memset(&channel, 0, sizeof(channel));
        strcpy(channel.name, "--");
    }
    if (number != temp.number) {
        channel_screen_forget_changes();
        temp.number = number;
        return;
    }
    if (temp.what & TEMP_SQL) {
        channel.sql = temp.sql;
    }
    if (temp.what & TEMP_POWER) {
        channel.libre_dmr_power = temp.power;
    }
    if (temp.what & TEMP_MODE) {
        channel.mode = temp.mode;
    }
    if (temp.what & TEMP_WIDE) {
        channel.flag4 = (uint8_t)(temp.wide ? (channel.flag4 | FLAG4_BANDWIDTH_25K) : (channel.flag4 & ~FLAG4_BANDWIDTH_25K));
    }
    if (temp.what & TEMP_DGID) {
        codeplug_set_ysf_dgid(&channel, temp.dgid);
    }
    if (temp.what & TEMP_GROUP) {
        channel.rx_group_list = temp.group;
    }
}

// For the channel details: the channel as it is in the codeplug (the changes made with the keys gone), changed there
// in place and written by them
codeplug_channel_t *channel_screen_edit(void)
{
    if (has_channel) {
        channel_screen_forget_changes();
        load();
    }
    return has_channel ? &channel : NULL;
}

static scan_kind_t scan_kind(void)
{
    return scan_kind_of(channel.mode);
}

static uint32_t scan_dwell(void)
{
    return scan_dwell_ms(scan_kind());
}

// The "all channels" scan with zones chosen (scan_zones.c, #586): the channels of those zones, by number - 1
static uint8_t scan_members[CODEPLUG_CHANNELS_MAX / 8];
static bool scan_members_on;

static void scan_members_build(void)
{
    static codeplug_zone_t z; // 176 bytes: not on the UI task's stack

    scan_members_on = (zone.index < 0) && (scan_zones_count() > 0);
    if (!scan_members_on) {
        return;
    }
    memset(scan_members, 0, sizeof(scan_members));
    for (int i = 0; i < (codeplug_zone_count() - 1); i++) { // the last one is "all channels"
        if (!codeplug_get_zone(i, &z) || !scan_zones_has(z.index)) {
            continue;
        }
        for (int k = 0; k < z.channel_count; k++) {
            int n = z.channels[k];

            if ((n >= 1) && (n <= CODEPLUG_CHANNELS_MAX)) {
                scan_members[(n - 1) / 8] |= (uint8_t)(1u << ((n - 1) % 8));
            }
        }
    }
}

static bool scan_skipped(int at)
{
    int number = zone_channel(at);
    codeplug_channel_t c;

    if ((number == 0) ||
        (scan_members_on && !((scan_members[(number - 1) / 8] >> ((number - 1) % 8)) & 1)) || // not a chosen zone's
        !codeplug_get_channel(number, &c) ||
        (c.flag4 & ((zone.index >= 0) ? FLAG4_ZONE_SKIP : FLAG4_ALL_SKIP))) {
        return true;
    }
    return scan_skipped_has(&scan_skipped_channels, (uint32_t)number);
}

// The next channel to scan, -1: none left (all skipped)
static int scan_next(void)
{
    int size = zone_size();

    for (int i = 1; i <= size; i++) {
        int at = (((position + (i * scan.direction)) % size) + size) % size;

        if ((at != position) && !scan_skipped(at)) {
            return at;
        }
    }
    return -1;
}

static void scan_begin(int direction)
{
    int at;

    if (zone_size() < 2) {
        ui_key_beep(SOUND_ERROR);
        return;
    }
    scan.direction = (int8_t)direction;
    scan_members_build();
    at = scan_next();
    if (at < 0) {
        ui_key_beep(SOUND_ERROR);
        return;
    }
    reversed = false;
    direct_channel = 0;
    if (scan_skipped(position)) {
        position = at; // starts on a channel it scans
        load();
    }
    priority_at = -1;
    priority_back = -1;
    priority_ms = systime_get_ms();
    for (int i = 0, number = scan_priority_channel(); (number != 0) && (i < zone_size()); i++) {
        if ((zone_channel(i) == number) && !scan_skipped(i)) {
            priority_at = i;
            break;
        }
    }
    scan_start(&scan, scan_dwell(), direction);
}

// Where the scan goes from a channel without a signal: the priority channel when its time came, else at (-1: none)
static int priority_step(int at)
{
    uint32_t now = systime_get_ms();

    if (priority_back >= 0) { // back from a look
        at = priority_back;
        priority_back = -1;
        return scan_skipped(at) ? scan_next() : at;
    }
    if ((priority_at < 0) || (at < 0) || (at == priority_at) || (position == priority_at)) {
        if ((at == priority_at) || (position == priority_at)) {
            priority_ms = now; // passed it anyway
        }
        return at;
    }
    if ((now - priority_ms) < PRIORITY_EVERY_MS) {
        return at;
    }
    priority_ms = now;
    priority_back = at;
    return priority_at;
}

// On the timer while scanning; true: redraw
static bool scan_step(void)
{
    bool was_active = scan.active;
    int at;

    if (!scan_tick(&scan, scan_kind())) {
        return was_active && !scan.active; // stopped (stop mode)
    }
    at = priority_step(scan_next());
    if (at < 0) {
        scan_stop(&scan);
        return true;
    }
    position = at;
    load();
    scan_moved(&scan, scan_dwell());
    return true;
}

// The zone line ("Zone1  3/16") and the channel name, in UTF-8
static void format_names(char *zone_text, size_t zone_size_bytes, char *name, size_t name_size)
{
    char zone_name[48];

    if (zone.index >= 0) {
        codeplug_text_name(zone.name, CODEPLUG_NAME_LENGTH, zone_name, sizeof(zone_name));
        snprintf(zone_text, zone_size_bytes, "%s  %d/%d", zone_name, position + 1, zone_size());
    } else {
        snprintf(zone_text, zone_size_bytes, "%d/%d", position + 1, zone_size());
    }
    codeplug_text_name(channel.name, CODEPLUG_NAME_LENGTH, name, name_size);
}

// At the start, and back from the menus: the zone of the settings (the zone list may have changed it)
static int position_of(int number);

static void enter(void *arg)
{
    static bool started = false;
    static bool sorted = false;
    int current = (settings_valid() && (settings.current_zone >= 0)) ? settings.current_zone : 0;

    (void)arg;
    ysf_hash_cancel();
    green_down = false;
    red_down = false;
    direct_channel = 0;
    bool sort = (settings.bitfield_options & BIT_SORT_DISTANCE) != 0;
    bool changed = zone_changed;

    zone_changed = false;
    if (!started || changed || (current != zone_number) || (sort != sorted)) {
        started = true;
        sorted = sort; // the distance sort turned on or off in the quick menu: the zone read again
        select_zone(current);
    } else if (zone.index < 0) {
        // "All channels": a channel written since (VFO --> New channel takes the lowest free number) moves the
        // channels above it one place on, so the position carried over here would name a different channel
        int at = position_of(channel_screen_channel);

        if (at >= 0) {
            position = at;
        }
    }
    load(); // the channel may have been written (channel details, VFO --> channel) or the zone changed (zone list)
    scan_on_boot_enter(dual_watch_show()); // dual watch on: shown over this screen, its selected path this channel
}

void channel_screen_zone_changed(void)
{
    zone_changed = true;
}

static void leave(void)
{
    scan_stop(&scan); // a screen over it: the scan ends
}

static void channel_changed(int new_position)
{
    position = new_position;
    if (position == 0) {
        ui_key_beep(SOUND_KEY_FIRST_ITEM);
    }
    reversed = false;
    load();
}

// The position of a channel number in the zone; -1: not in it
static int position_of(int number)
{
    if (zone.index < 0) { // all channels: the channels in use before it
        int at = 0;

        if (!codeplug_channel_in_use(number)) {
            return -1;
        }
        for (int n = CODEPLUG_CHANNELS_MIN; n < number; n++) {
            at += codeplug_channel_in_use(n) ? 1 : 0;
        }
        return at;
    }
    for (int at = 0; at < zone.channel_count; at++) {
        if (zone.channels[at] == number) {
            return at;
        }
    }
    return -1;
}

bool channel_screen_select(int number, int own_zone)
{
    int at;

    if ((number < CODEPLUG_CHANNELS_MIN) || !codeplug_channel_in_use(number)) {
        return false;
    }
    // In its own zone (the dual watch path's: where it was picked, #457); without one in the zone shown (or the
    // settings' one, the screen not shown yet); else in all channels. The last used channel of the zone is written by
    // load(): the screen's enter, which may read the zone again, finds it there
    if ((own_zone >= 0) && (own_zone < codeplug_zone_count())) {
        if (own_zone != zone_number) {
            select_zone(own_zone);
        }
        at = position_of(number);
    } else {
        at = position_of(number);
        if ((at < 0) && (settings.current_zone >= 0)) {
            select_zone(settings.current_zone);
            at = position_of(number);
        }
    }
    if (at < 0) {
        select_zone(codeplug_zone_count() - 1);
        at = position_of(number);
    }
    if (at < 0) {
        return false;
    }
    settings.current_zone = (int16_t)zone_number; // the screen's enter keeps this zone
    settings_changed();
    position = at;
    reversed = false;
    direct_channel = 0;
    load();
    return true;
}

void channel_screen_set_squelch(uint8_t sql)
{
    if (has_channel) {
        channel.sql = (uint8_t)CLAMP(sql, 0, SQUELCH_MAX);
        keep(TEMP_SQL);
    }
}

int channel_screen_typed(void)
{
    return direct_channel;
}

static void zone_step(int step)
{
    select_zone(zone_number + step);
    settings.current_zone = (int16_t)zone_number; // saved with the next settings save
    settings_changed();
    channel_changed(position);
    if (zone_number == 0) {
        ui_key_beep(SOUND_KEY_FIRST_ITEM); // as uiChannelMode.c: the first zone, the first channel
    }
}

// increasePowerLevel(), decreasePowerLevel(): the channel's power for now (temp; the channel details change its own).
// A channel without one (0) starts from the radio's default power
static void power_step(int direction, bool to_user)
{
    int level = (channel.libre_dmr_power != 0) ? (channel.libre_dmr_power - 1) : settings.tx_power_level;

    if (to_user) {
        level = POWER_USER;
    } else {
        level = CLAMP(((level > POWER_LEVEL_MAX) ? POWER_LEVEL_MAX : level) + direction, 0, POWER_LEVEL_MAX);
    }
    if (channel.libre_dmr_power != (uint8_t)(level + 1)) {
        channel.libre_dmr_power = (uint8_t)(level + 1);
        keep(TEMP_POWER);
    }
    if (level == 0) {
        ui_key_beep(SOUND_KEY_FIRST_ITEM);
    }
}

// uiChannelMode.c: from the band's default when the channel has none (0); the channel's for now (temp)
static void squelch_step(int direction)
{
    int sql = (channel.sql != 0) ? channel.sql : settings.squelch_defaults[radio_band_of(channel.rx_freq)];

    channel.sql = (uint8_t)CLAMP(sql + direction, SQUELCH_MIN, SQUELCH_MAX);
    keep(TEMP_SQL);
    if (channel.sql == SQUELCH_MIN) {
        ui_key_beep(SOUND_KEY_FIRST_ITEM);
    }
}

// The TG list key (group_pick.c): the TG list for now, as the other key changes; the TG and timeslot picked on the
// channel give way to it (its own contact again, as a VFO's after a TG list change, #516)
static void set_group(uint8_t number)
{
    if (has_channel && (channel.rx_group_list != number)) {
        channel.rx_group_list = number;
        keep(TEMP_GROUP);
        tx_target_channel_forget();
    }
}

// The number on the TG line: TG / PC n; a receive-only channel on its TG list alone (tx_target_t list_only, #459):
// TG None, the list's name before it
static void target_number(char *out, size_t size, bool pc, uint32_t number)
{
    if (target.list_only) {
        snprintf(out, size, "%s %s", text(TEXT_TG), text(TEXT_NONE));
    } else {
        snprintf(out, size, "%s %lu", text(pc ? TEXT_PC : TEXT_TG), (unsigned long)number);
    }
}

// SK2 while a call is shown: transmit to its TG (a private call: to the caller) on its timeslot
static void reply_to_call(void)
{
    dmr_call_t call;

    if ((channel.mode != CODEPLUG_MODE_DMR) || !dmr_call(&call)) {
        return;
    }

    bool pc = ((call.tg_or_pc >> 24) == TX_TARGET_PC_FLAG);
    uint32_t id = (pc ? call.source : call.tg_or_pc) & CODEPLUG_CONTACT_ID_MAX;
    uint32_t packed = id | (pc ? ((uint32_t)TX_TARGET_PC_FLAG << 24) : 0);

    if ((packed == target.id) && ((call.timeslot + 1) == target.timeslot)) {
        return;
    }
    tx_target_set(id, pc);
    tx_target_set_timeslot(call.timeslot + 1);
    ui_key_beep(SOUND_ACK);
}

// YSF, # (number_entry_open_dgid()): the DG-ID for now, as the other key changes
static void set_dgid(uint8_t dgid)
{
    if (has_channel) {
        codeplug_set_ysf_dgid(&channel, dgid);
        keep(TEMP_DGID);
    }
}

static bool do_action(keymap_action_t action)
{
    bool dmr = (channel.mode == CODEPLUG_MODE_DMR);
    bool analog = codeplug_mode_is_analog(channel.mode); // as the VFO: P25, NXDN, M17 have TGs too, not DTMF

    switch (action) {
        case KEYMAP_NUMBER_ENTRY:
            if (channel.mode == CODEPLUG_MODE_YSF) {
                number_entry_open_dgid(codeplug_ysf_dgid(&channel), set_dgid); // YSF has no TG: its DG-ID
            } else if (channel.mode == CODEPLUG_MODE_DSTAR) {
                ui_push(&pick_list_screen, (void *)&dstar_your_list); // D-STAR has no TG: YOUR (#524)
            } else {
                ui_push(&number_entry_screen, analog ? NUMBER_ENTRY_DTMF : NUMBER_ENTRY_TX_TARGET);
            }
            return false;
        case KEYMAP_CONTACT_LIST:
            contacts_open_quick_list(analog);
            return false;
        case KEYMAP_REVERSE_REPEATER:
            reversed = !reversed;
            break;
        case KEYMAP_TS_OR_BANDWIDTH:
            if (lockouts_followed_group(false)) {
                break;
            }
            if (dmr) {
                tx_target_toggle_timeslot(&channel);
                compute_radio_channel();
                ui_key_beep((radio_ch.flag2 & FLAG2_TIMESLOT_2) ? SOUND_KEY_FIRST_ITEM : SOUND_KEY); // back to TS1
            } else if (channel.mode == CODEPLUG_MODE_FM) { // AM and SSB have their own filters
                channel.flag4 ^= FLAG4_BANDWIDTH_25K;
                keep(TEMP_WIDE);
                ui_key_beep((channel.flag4 & FLAG4_BANDWIDTH_25K) ? SOUND_KEY_FIRST_ITEM : SOUND_KEY);
            }
            break;
        case KEYMAP_TS_CLEAR:
            if (!lockouts_followed_group(true) && dmr) {
                tx_target_clear_timeslot();
            }
            break;
        case KEYMAP_MODE: // FM, AM, USB, LSB, DMR
            channel.mode = codeplug_mode_step(channel.mode, 1);
            keep(TEMP_MODE);
            ui_key_beep((channel.mode == CODEPLUG_MODE_FM) ? SOUND_KEY_FIRST_ITEM : SOUND_KEY);
            break;
        case KEYMAP_TG_OR_SQUELCH_UP:
        case KEYMAP_TG_OR_SQUELCH_DOWN: {
            int step = (action == KEYMAP_TG_OR_SQUELCH_UP) ? 1 : -1;

            if (analog) {
                squelch_step(step);
            } else if (tx_target_step_group(&channel, step) == 0) {
                ui_key_beep(SOUND_KEY_FIRST_ITEM);
            }
            break;
        }
        case KEYMAP_POWER_UP:
        case KEYMAP_POWER_DOWN:
            power_step((action == KEYMAP_POWER_UP) ? 1 : -1, false);
            break;
        case KEYMAP_POWER_USER:
            power_step(0, true);
            break;
        case KEYMAP_ZONE_UP:
        case KEYMAP_ZONE_DOWN:
            zone_step((action == KEYMAP_ZONE_UP) ? 1 : -1);
            return true;
        case KEYMAP_TG_FROM_CALL:
            reply_to_call();
            break;
        case KEYMAP_FM_RADIO:
            ui_push(&fm_radio_screen, NULL);
            break;
        case KEYMAP_SCAN:
        case KEYMAP_SCAN_DOWN:
            scan_begin((action == KEYMAP_SCAN) ? 1 : -1);
            break;
        case KEYMAP_APRS_TOGGLE:
            aprs_toggle();
            return true;
        case KEYMAP_APRS_SEND:
            aprs_send();
            return true;
        case KEYMAP_LOCK:
            lock_screen_lock(true, lock_screen_is_ptt_locked());
            return true;
        case KEYMAP_P25_HOLD:
            (void)lockouts_hold_followed_group();
            return true;
        case KEYMAP_TG_LIST:
            if (has_channel) {
                (void)group_pick_open(channel.mode, channel.rx_group_list, set_group);
            }
            return false;
        case KEYMAP_DUAL_WATCH: // on: its screen over this one, this channel its selected path (off: dual_watch.c)
            dual_watch_set(true);
            (void)dual_watch_show();
            return false;
        case KEYMAP_MONITOR:
        case KEYMAP_MONITOR_HOLD: {
            bool on = (action == KEYMAP_MONITOR) ? !radio_monitoring() : keymap_held();

            if (on && !analog) {
                ui_notify(TEXT_KEY_MONITOR, TEXT_MONITOR_ANALOG_ONLY, UI_NOTICE_INFO, MONITOR_NOTICE_MS);
            } else {
                radio_monitor(on ? &channel : NULL);
            }
            return true;
        }
        default:
            return false;
    }
    return true;
}

// The digits: a channel number of the zone, gone to with the left key (uiChannelMode.c directChannelNumber); the
// right key drops it
static bool direct_channel_key(const ui_event_t *ev)
{
    int digit = ui_key_digit(ev->key);

    if ((ev->type == UI_EVENT_KEY_PRESS) && (digit >= 0) && !(ev->modifiers & SIDE_KEYS)) {
        direct_channel = (direct_channel * 10) + digit;
        if ((direct_channel == 0) || (direct_channel > zone_size())) {
            direct_channel = 0;
            ui_key_beep(SOUND_ERROR);
        }
        return true;
    }
    if ((direct_channel == 0) || (ev->type != UI_EVENT_KEY_RELEASE)) {
        return false;
    }
    if ((ev->key == UI_KEY_GREEN) && green_down) {
        green_down = false;
        channel_changed(direct_channel - 1);
        direct_channel = 0;
        return true;
    }
    if ((ev->key == UI_KEY_RED) && red_down) {
        red_down = false;
        direct_channel = 0;
        return true;
    }
    return false;
}

// * held on a scan's channel: its skip flag set in the codeplug (Zone Skip, or All Skip in all channels)
static bool skip_for_good(int number)
{
    codeplug_channel_t c;

    if ((number == 0) || !codeplug_get_channel(number, &c)) {
        return false;
    }
    c.flag4 |= ((zone.index >= 0) ? FLAG4_ZONE_SKIP : FLAG4_ALL_SKIP);
    return codeplug_write_channel(number, &c);
}

int channel_screen_scanning(void)
{
    return scan_on_signal(&scan) ? 2 : (scan.active ? 1 : 0);
}

bool channel_screen_lock_out(int number)
{
    return skip_for_good(number);
}

static bool handle_key(const ui_event_t *ev)
{
    keymap_action_t action;

    switch (scan_key(&scan, ev)) {
        case SCAN_KEY_SKIP:
            ui_key_beep(scan_skipped_add(&scan_skipped_channels, (uint32_t)zone_channel(position)) ? SOUND_KEY
                                                                                                  : SOUND_ERROR);
            (void)keymap_action(ev, KEYMAP_SCREEN_CHANNEL);
            return true;
        case SCAN_KEY_SKIP_SAVED:
            ui_key_beep(skip_for_good(zone_channel(position)) ? SOUND_ACK : SOUND_ERROR);
            // fall through
        case SCAN_KEY_USED:
        case SCAN_KEY_STOPPED:
            (void)keymap_action(ev, KEYMAP_SCREEN_CHANNEL); // keeps the side key state
            return true;
        case SCAN_KEY_AGAIN:
            (void)keymap_action(ev, KEYMAP_SCREEN_CHANNEL);
            scan_begin(scan.direction);
            scan.move_now = true; // off the channel it stopped on: its call may still be on
            return true;
        default:
            break;
    }
    action = keymap_action(ev, KEYMAP_SCREEN_CHANNEL);

    if (ev->type == UI_EVENT_KEY_PRESS) {
        green_down |= (ev->key == UI_KEY_GREEN);
        red_down |= (ev->key == UI_KEY_RED);
    }
    if (action != KEYMAP_NONE) {
        direct_channel = 0;
        green_down = green_down && (ev->key != UI_KEY_GREEN); // the shortcut's key: not the menu or the VFO on its
        red_down = red_down && (ev->key != UI_KEY_RED);       // release (SK2 + the right key)
        return do_action(action);
    }
    if (quick_keys_home(ev)) {
        return true;
    }
    if (direct_channel_key(ev)) {
        return true;
    }

    switch (ev->type) {
        case UI_EVENT_KEY_PRESS:
        case UI_EVENT_KEY_REPEAT:
            if ((ev->key == UI_KEY_PTT) && (ev->type == UI_EVENT_KEY_PRESS)) {
                char zone_text[64];
                char name[48];

                format_names(zone_text, sizeof(zone_text), name, sizeof(name));
                tx_screen_open(zone_text, name, &radio_ch);
                return false;
            }
            if (((ev->key == UI_KEY_UP) || (ev->key == UI_KEY_DOWN)) && !(ev->modifiers & SIDE_KEYS) &&
                (zone_size() > 0)) {
                int step = (ev->key == UI_KEY_UP) ? 1 : -1;

                channel_changed((((position + step) % zone_size()) + zone_size()) % zone_size());
                return true;
            }
            return false;
        case UI_EVENT_KEY_LONG: // left key held: the channel grid
            if ((ev->key == UI_KEY_GREEN) && green_down) {
                green_down = false;
                ui_push(&channel_grid_screen, NULL);
            } else if (ev->key == UI_KEY_RED) {
                red_down = false;
            }
            return false;
        case UI_EVENT_KEY_RELEASE: // left key: the main menu (with SK2: the channel details), right key: the VFO
            if ((ev->key == UI_KEY_GREEN) && green_down) {
                green_down = false;
                if (ev->modifiers & UI_MODIFIER_SK2) {
                    ui_push(&channel_details_screen, NULL);
                } else {
                    ui_push(&list_screen, (void *)&main_menu);
                }
            } else if ((ev->key == UI_KEY_RED) && red_down) {
                red_down = false;
                vfo_screen_show();
            }
            return false;
        default:
            return false;
    }
}

static bool handle(const ui_event_t *ev)
{
    scan_on_boot_input(ev);
    if (lock_screen_filter(ev)) {
        return false;
    }
    if (has_channel) {
        ysf_hash_result_t hash =
            ysf_hash_event(ev, channel.mode == CODEPLUG_MODE_YSF, scan.active,
                           keymap_action(ev, KEYMAP_SCREEN_CHANNEL) == KEYMAP_NUMBER_ENTRY);

        if (hash == YSF_HASH_WAIT) {
            return true;
        }
        if (hash == YSF_HASH_DOUBLE) {
            ui_push(&number_entry_screen, NUMBER_ENTRY_YSF_ROOM);
            return true;
        }
        if (hash == YSF_HASH_SINGLE) {
            do_action(KEYMAP_NUMBER_ENTRY);
            return true;
        }
    }

    switch (ev->type) {
        case UI_EVENT_ROTARY:
            switch (scan_rotary(&scan, ev->steps)) {
                case SCAN_KEY_USED:
                    return true;
                case SCAN_KEY_AGAIN:
                    scan_begin(scan.direction);
                    scan.move_now = true; // off the channel it stopped on: its call may still be on
                    return true;
                default:
                    break;
            }
            if (zone_size() > 0) {
                channel_changed((((position + ev->steps) % zone_size()) + zone_size()) % zone_size());
            }
            return true;
        case UI_EVENT_KEY_PRESS:
        case UI_EVENT_KEY_REPEAT:
        case UI_EVENT_KEY_LONG:
        case UI_EVENT_KEY_RELEASE: {
            bool card = scan_card_shown(&scan);

            return handle_key(ev) || (card != scan_card_shown(&scan)); // a key took the scan's card away
        }
        case UI_EVENT_TIMER: {
            bool redraw = false;

            if (scan_on_boot_take()) {
                scan_begin(1);
                ui_key_beep(SOUND_KEY); // nothing to scan: quiet, no error beep left for the next key
                return true;
            }
            if (scan.active) {
                redraw = scan_step();
                redraw = scan_view_changed(&scan) || redraw;
                if (scan.active) {
                    ui_timer_start(SCAN_TICK_MS);
                }
            }
            return redraw;
        }
        case UI_EVENT_DATA:
            if ((ev->what & UI_DATA_CLI_SET) && has_channel && cli_apply_set(&channel)) {
                return true; // a test's values (cli_ui.c): this channel's until it is loaded again, not written
            }
            if ((ev->what & UI_DATA_AUTOLOCK) && !lock_screen_is_keypad_locked()) {
                lock_screen_auto_lock();
                return false;
            }
            if ((ev->what & UI_DATA_DUAL_WATCH) && dual_watch_show()) {
                return false; // the dual watch back after a scan (dual_watch_scan_ended())
            }
            return true; // the status bar shows the battery and the time, the S meter the signal
        default:
            return false;
    }
}

// The power of the bottom bar: the channel's, else the settings'; "Rx only" when it can't transmit
static const char *power_text(void)
{
    int power = (channel.libre_dmr_power != 0) ? (channel.libre_dmr_power - 1) : settings.tx_power_level;

    return (codeplug_mode_can_transmit(channel.mode) && codeplug_frequency_can_transmit(channel.tx_freq) &&
            !codeplug_channel_rx_only(&channel))
               ? bars_power_label((power < 10) ? power : 9)
               : text(TEXT_RX_ONLY); // AM, USB, LSB; the aviation band; Rx Only set; a P25 control channel
}

static void draw(void)
{
    bars_status_t status = {0};
    channel_panel_data_t panel = {0};
    bars_mode_t bottom = {0};
    s_meter_data_t meter = {0};
    char zone_text[64];
    char name[48];
    char freq[24];
    char tx_freq[24];
    char line[24];
    char cc_text[20];
    char detail[24];
    char dist_text[16];
    char squelch[24];
    scan_card_t scan_card;
    char scan_title[32];
    char scan_right[24];
    uint32_t now = ui_frame_ms();
    dmr_call_t call;
    p25_call_t p25;
    nxdn_call_t nxdn;
    m17_call_t m17;
    ysf_call_t ysf;
    dstar_call_t dstar;
    mdc_rx_call_t mdc;
    mdc_rx_dtmf_t dtmf;
    tetra_result_t tetra;

    if ((channel.mode == CODEPLUG_MODE_DMR) && frame_dmr_call(&call)) {
        format_names(zone_text, sizeof(zone_text), name, sizeof(name));
        qso_panel_draw(&call, name, power_text());
        return;
    }
    if ((channel.mode == CODEPLUG_MODE_P25) && frame_p25_call(&p25) && p25.src_known) {
        format_names(zone_text, sizeof(zone_text), name, sizeof(name));
        qso_panel_draw_p25(&p25, name, power_text());
        return;
    }
    if ((channel.mode == CODEPLUG_MODE_NXDN) && frame_nxdn_call(&nxdn) && (nxdn.src != 0)) {
        format_names(zone_text, sizeof(zone_text), name, sizeof(name));
        qso_panel_draw_nxdn(&nxdn, name, power_text());
        return;
    }
    if ((channel.mode == CODEPLUG_MODE_M17) && frame_m17_call(&m17) && m17.src[0]) {
        format_names(zone_text, sizeof(zone_text), name, sizeof(name));
        qso_panel_draw_m17(&m17, name, power_text());
        return;
    }
    if ((channel.mode == CODEPLUG_MODE_YSF) && frame_ysf_call(&ysf)) {
        format_names(zone_text, sizeof(zone_text), name, sizeof(name));
        qso_panel_draw_ysf(&ysf, name, power_text());
        return;
    }
    if ((channel.mode == CODEPLUG_MODE_DSTAR) && frame_dstar_call(&dstar)) {
        format_names(zone_text, sizeof(zone_text), name, sizeof(name));
        qso_panel_draw_dstar(&dstar, name, power_text());
        return;
    }
    if ((channel.mode == CODEPLUG_MODE_TETRA) && frame_tetra_cell(&tetra)) {
        format_names(zone_text, sizeof(zone_text), name, sizeof(name));
        qso_panel_draw_tetra(&tetra, name);
        return;
    }
    if ((channel.mode == CODEPLUG_MODE_FM) && frame_mdc_call(&mdc)) {
        format_names(zone_text, sizeof(zone_text), name, sizeof(name));
        qso_panel_draw_mdc(&mdc, (channel.flag4 & FLAG4_BANDWIDTH_25K) != 0, name, power_text());
        return;
    }
    if ((channel.mode == CODEPLUG_MODE_FM) && frame_dtmf(&dtmf)) {
        format_names(zone_text, sizeof(zone_text), name, sizeof(name));
        qso_panel_draw_dtmf(dtmf.symbols, (channel.flag4 & FLAG4_BANDWIDTH_25K) != 0, name, power_text());
        return;
    }
    meter.active = true;
    meter.open = frame_receiving();
    s_meter_set_signal(&meter, frame_signal_dbm());
    status.state = meter.open ? BARS_RECEIVING : BARS_IDLE;
    status.scanning = scan.active;

    format_names(zone_text, sizeof(zone_text), name, sizeof(name));
    // the scan's card instead of the TX frequency: its state, how many are left out (nuisance delete)
    if (scan_card_shown(&scan)) {
        scan_card_fill(&scan, &scan_card, scan_title, sizeof(scan_title));
        if (scan_skipped_channels.count) {
            snprintf(scan_right, sizeof(scan_right), "%s %u", text(TEXT_SCAN_SKIPPED),
                     (unsigned)scan_skipped_channels.count);
            scan_card.right = scan_right;
        }
        panel.scan = &scan_card;
    }
    if (direct_channel > 0) {
        snprintf(name, sizeof(name), "-> %d", direct_channel);
    }
    // 5 decimals as the VFO's (the large ones: the last two small, freq_text.h); "MHz": channel_panel.c
    snprintf(freq, sizeof(freq), "%lu.%05lu", (unsigned long)(radio_ch.rx_freq / 100000),
             (unsigned long)(radio_ch.rx_freq % 100000));
    snprintf(tx_freq, sizeof(tx_freq), "%lu.%05lu", (unsigned long)(radio_ch.tx_freq / 100000),
             (unsigned long)(radio_ch.tx_freq % 100000));
    panel.zone = zone_text;
    panel.name = name;
    panel.frequency = freq;
    // receive only: no TX row, its room to the callers or the name (#648); the bottom bar says "Rx only"
    panel.tx_frequency = codeplug_channel_rx_only(&radio_ch) ? NULL : tx_freq;
    panel.own_position = extra_option(EXTRA_OPTION_OWN_POSITION); // the own GPS position, over the callers
    // rows hidden by the display options: their room goes to the name (channel_panel.c)
    if (extra_option(EXTRA_OPTION_HIDE_FREQUENCY)) {
        panel.removed |= CHANNEL_PANEL_FREQUENCIES;
    }
    if (extra_option(EXTRA_OPTION_HIDE_RECENT_CALLERS)) {
        panel.removed |= CHANNEL_PANEL_RECENT_ROWS;
    }
    panel.line_icon = ICONS_COUNT;

    if (channel.mode == CODEPLUG_MODE_DMR) {
        // the timeslot and the colour code in the bottom bar (DMR's bandwidth is always 12.5K): the status bar
        // keeps room for the unread messages, the TG line for a long name
        snprintf(cc_text, sizeof(cc_text), "TS%d  CC%d", target.timeslot, codeplug_colour_code(&channel));
        if (target.id != 0) {
            bool pc = ((target.id >> 24) == TX_TARGET_PC_FLAG);

            panel.line_icon = pc ? ICONS_CONTACT : ICONS_TALKGROUP;
            panel.line_text = target.name;
            target_number(detail, sizeof(detail), pc, target.id & CODEPLUG_CONTACT_ID_MAX);
            if (strcmp(detail, target.name) != 0) {
                panel.line_detail = detail;
            }
        }
        bottom.mode = "DMR";
        bottom.item2 = NULL;
        bottom.right = cc_text; // right aligned
    } else if (channel.mode == CODEPLUG_MODE_P25) {
        // P25: the talk group transmitted to (tx_target_apply()), the NAC on its line (not in the status bar: it is
        // long, and the status bar has the GPS and scan icons too)
        char nac[12];

        codeplug_text_nac(p25_radio_shown_nac(codeplug_p25_nac(&channel)), nac, sizeof(nac));
        // "CC": trunk following, the control channel heard (p25_radio_control_heard()); "HOLD": a talk group held
        snprintf(cc_text, sizeof(cc_text), "%s%s",
                 (p25_radio_held_group() != 0) ? "HOLD  " : (p25_radio_control_heard() ? "CC  " : ""), nac);
        panel.line_icon = ICONS_TALKGROUP;
        panel.line_right = cc_text;
        if (target.id != 0) {
            panel.line_text = target.name;
            target_number(detail, sizeof(detail), false, target.id & 0xFFFF);
            if (strcmp(detail, target.name) != 0) {
                panel.line_detail = detail;
            }
        }
        bottom.mode = "P25";
        bottom.item2 = "12.5K";
    } else if (channel.mode == CODEPLUG_MODE_NXDN) {
        // NXDN48: as P25, the group or unit transmitted to (tx_target_apply()), the RAN on its line
        bool pc = ((target.id >> 24) == TX_TARGET_PC_FLAG);

        snprintf(cc_text, sizeof(cc_text), "RAN %u", (unsigned)codeplug_nxdn_ran(&channel));
        panel.line_icon = pc ? ICONS_CONTACT : ICONS_TALKGROUP;
        panel.line_right = cc_text;
        if (target.id != 0) {
            panel.line_text = target.name;
            target_number(detail, sizeof(detail), pc, target.id & 0xFFFF);
            if (strcmp(detail, target.name) != 0) {
                panel.line_detail = detail;
            }
        }
        bottom.mode = "NXDN";
        bottom.item2 = codeplug_channel_nxdn96(&channel) ? "12.5K" : "6.25K"; // NXDN96, NXDN48
    } else if (channel.mode == CODEPLUG_MODE_M17) {
        // M17: to ALL (m17_radio.h), the CAN on its line
        snprintf(cc_text, sizeof(cc_text), "CAN %u", (unsigned)codeplug_m17_can(&channel));
        panel.line_icon = ICONS_TALKGROUP;
        panel.line_text = text(TEXT_ALL);
        panel.line_right = cc_text;
        bottom.mode = "M17";
        bottom.item2 = "12.5K";
    } else if (channel.mode == CODEPLUG_MODE_YSF) {
        // YSF: to ALL (ysf_radio.h), the DG-ID on its line
        snprintf(cc_text, sizeof(cc_text), "DG-ID %u", (unsigned)codeplug_ysf_dgid(&channel));
        panel.line_icon = ICONS_TALKGROUP;
        panel.line_text = text(TEXT_ALL);
        panel.line_right = cc_text;
        bottom.mode = "YSF";
        bottom.item2 = "12.5K";
    } else if (channel.mode == CODEPLUG_MODE_DSTAR) {
        // D-STAR: every call received (dstar_radio.h), YOUR as sent beside
        panel.line_icon = ICONS_TALKGROUP;
        panel.line_text = text(TEXT_ALL);
        panel.line_right = dstar_radio_your();
        bottom.mode = "D-STAR";
        bottom.item2 = "12.5K";
    } else if (channel.mode == CODEPLUG_MODE_TETRA) {
        // receive only: no cell followed yet (the cell's panel once there is, qso_panel_draw_tetra())
        panel.line_text = text(TEXT_TETRA_SEARCHING);
        bottom.mode = "TETRA";
        bottom.item2 = "25K";
    } else {
        uint16_t tone = (channel.rx_tone != CODEPLUG_CSS_NONE) ? channel.rx_tone : channel.tx_tone;

        if (tone != CODEPLUG_CSS_NONE) {
            tones_format(tone, line, sizeof(line));
            panel.line_icon = ICONS_TONE;
            panel.line_text = line;
        }
        bottom.mode = codeplug_mode_name(channel.mode);
        bottom.item2 = (((channel.mode == CODEPLUG_MODE_FM) && (channel.flag4 & FLAG4_BANDWIDTH_25K)) ? "25K" : "12.5K");
        if (codeplug_mode_is_ssb(channel.mode)) {
            bottom.item2 = "3K";
        }
        // the squelch always on the line, right, after its icon, as the VFO screen shows it
        int sql = (channel.sql != 0) ? channel.sql : settings.squelch_defaults[radio_band_of(channel.rx_freq)];

        snprintf(squelch, sizeof(squelch), "%d%%", (sql - SQUELCH_MIN) * SQUELCH_PERCENT_STEP);
        panel.line_right_monitor = radio_monitoring_channel(&channel); // "Monitor" in its place (#313)
        panel.line_right = panel.line_right_monitor ? text(TEXT_KEY_MONITOR) : squelch;
        panel.line_right_squelch = true;
    }
    if (reversed) { // on the right; DMR's timeslot and colour code there: in the middle
        if (bottom.right == NULL) {
            bottom.right = text(TEXT_UI_REVERSED);
        } else { // reversed on the right as always; the timeslot and colour code at a place of their own
            bottom.item2 = bottom.right;
            bottom.item2_fixed = true;
            bottom.right = text(TEXT_UI_REVERSED);
        }
    }

    // The last heard callers on a digital channel, only of its mode. The line above is the channel's TX contact, so
    // each row carries the caller's own TG (or PC); a callsign mode's (M17, YSF, D-STAR) its destination.
    if (!extra_option(EXTRA_OPTION_HIDE_RECENT_CALLERS) && codeplug_mode_is_digital(channel.mode)) {
        // read and formatted once per frame (ui_frame()), not in each strip: the callers' names come from the ID
        // database in the SPI flash
        if ((recent_frame != ui_frame()) || !recent_valid) {
            recent_frame = ui_frame();
            recent_valid = true;
            recent_found = 0;
            for (int i = 0; (i < last_heard_count()) && (recent_found < CHANNEL_PANEL_RECENT); i++) {
                if (!last_heard_get(i, &recent_entry)) {
                    break;
                }
                if (last_heard_mode(&recent_entry) != channel.mode) {
                    continue;
                }
                last_heard_format_caller(&recent_entry, recent_name[recent_found], sizeof(recent_name[recent_found]));
                last_heard_format_elapsed(&recent_entry, now, recent_when[recent_found],
                                          sizeof(recent_when[recent_found]));
                if (last_heard_is_callsign(&recent_entry)) {
                    snprintf(recent_detail[recent_found], sizeof(recent_detail[recent_found]), "%s",
                             recent_entry.called);
                } else if ((recent_entry.tg_or_pc >> 24) == LAST_HEARD_PC_FLAG) {
                    snprintf(recent_detail[recent_found], sizeof(recent_detail[recent_found]), "%s", text(TEXT_PC));
                } else {
                    snprintf(recent_detail[recent_found], sizeof(recent_detail[recent_found]), "%s %lu",
                             text(TEXT_TG), (unsigned long)(recent_entry.tg_or_pc & CODEPLUG_CONTACT_ID_MAX));
                }
                recent_found++;
            }
        }
        for (uint8_t i = 0; i < recent_found; i++) {
            panel.recent[i] = recent_name[i];
            panel.recent_detail[i] = recent_detail[i];
            panel.recent_when[i] = recent_when[i];
        }
        panel.recent_count = recent_found;
    }

    if (extra_option(EXTRA_OPTION_SHOW_CHANNEL_DIST) && format_channel_distance(&channel, dist_text, sizeof(dist_text))) {
        panel.line_distance = dist_text;
    }

    bottom.item1 = power_text();

    bars_draw_status(&status);
    channel_panel_draw(&panel);
    meter.compact = true; // as on the VFO screen and the caller panel
    s_meter_draw(S_METER_Y, &meter);
    bars_draw_mode(&bottom);
}

const ui_screen_t channel_screen = {
    .enter = enter,
    .leave = leave,
    .handle = handle,
    .draw = draw,
    .channel = radio_channel,
};
