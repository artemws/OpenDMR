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

#ifndef DM32_WIDGETS_H
#define DM32_WIDGETS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "ui.h"
#include "icons.h"
#include "theme.h"
#include "framebuffer.h"
#include "font.h"
#include "layout_fit.h"

// Building blocks of the screens (docs/ui-design.md, 5 and 6.5). They only draw what they are given, in LCD pixels;
// the screens collect the radio data. Areas of the screen:
#define WIDGET_STATUS_BAR_HEIGHT 32 // y 0 .. 31, then a 2 px line
#define WIDGET_MAIN_TOP          34
#define WIDGET_BOTTOM_BAR_TOP    282 // 2 px line, then the bar down to 319
#define WIDGET_HINT_BAR_TOP      290 // the hint bar (bars_draw_keys(), bars_draw_hints()): the mode bar's band to 319
#define WIDGET_MARGIN            12  // left and right

// ---- Cards (card.c): the true colour style (docs/ui-design.md) ----
// The case's bezel may hide up to WIDGET_SAFE px on the left and right: nothing that must be seen nearer the edges
#define WIDGET_SAFE        10
#define WIDGET_CORNER      3 // every corner cut: the cards, chips, tags, the mode box, the tiles, the notice
#define CARD_RADIUS        WIDGET_CORNER
#define CARD_RADIUS_SLIM   WIDGET_CORNER // a slim card's (a frequency on one line)
#define CARD_EDGE          8 // the colour edge on a card's left (receive, transmit, the selected path)
#define WIDGET_CHIP_HEIGHT 24

// A card over rows [y0, y1) between the safe margins; edge: its colour edge (native colour), or none
// The display style (Display options, #368): classic (the controls as up to 0.11), else colour; each control that
// has both asks it
bool widgets_classic(void);
void card_draw(int32_t y0, int32_t y1, int32_t radius, bool has_edge, uint16_t edge);
// The same at any x and width (a bubble, a box on a page)
void card_box_draw(int32_t x, int32_t y, int32_t w, int32_t h, int32_t radius, bool has_edge, uint16_t edge);
// A level 0 - 100 as a bar: the empty part faint, the rest in colour (list values "N%", timers, progress)
void level_bar_draw(int32_t x, int32_t y, int32_t w, int32_t h, int level, theme_colour_t colour);
void level_bar_draw_vertical(int32_t x, int32_t y, int32_t w, int32_t h, int level, theme_colour_t colour); // up
// A faint 1 px line (between list rows, sections of a page)
void separator_draw(int32_t x, int32_t y, int32_t w);
// A solid tag: white icon and text on a box of fill (the transmit path, a satellite in its pass); returns the x after
int32_t tag_draw(int32_t x, int32_t y, int32_t h, icons_id_t icon, const char *text, const font_t *font,
                 theme_colour_t fill);
int32_t tag_width(icons_id_t icon, const char *text, const font_t *font); // its width (a place kept for it)
// A page's first line (under the status bar): a name bold on the left, a value on the right (VFO A / the step, the
// channel / the caller's ID, what is transmitted / its frequency)
#define HEADER_LINE_Y 38
void header_line_draw(int32_t y, const char *left, const char *right);
#define CARD_FRAME    2  // a framed card's frame
#define CARD_LIT_TINT 14 // of 256: a lit card's face toward its colour (card_draw_framed()): faint, the text over it
void card_draw_framed(int32_t y0, int32_t y1, int32_t radius, uint16_t colour, int32_t tint, bool edge);
// The same at any x and width (the notice bubble)
void card_box_framed_draw(int32_t x, int32_t y, int32_t w, int32_t h, int32_t radius, uint16_t colour, int32_t tint,
                          bool edge);
#define CARD_FADE 160 // of 256: a faded card toward the background
void card_draw_faded(int32_t y0, int32_t y1, int32_t radius, bool has_edge, uint16_t edge);
#define CARD_EDGE_DIM 160 // of 256: the edge of a card not selected toward the card's face
// An edge colour dimmed: the card of the two that the keys don't change (the VFO's receive or transmit frequency)
uint16_t card_edge_dimmed(uint16_t edge);

// A banner above the bottom bar (ui_notify_banner()): a white card, a blue badge with a map pin, title bold on the
// left, right in blue on the right (whole), line dim under them; each cut to its room. menu: the menu key's mark at
// the line's right end (the key does something on it)
void card_banner_draw(const char *title, const char *right, const char *line, bool menu);

// A card y .. y + h - 1 with a compass on the left, its arrow to bearing (degrees, 0 north), distance large on the
// right and direction under it (an APRS station: aprs_station.c)
void compass_card_draw(int32_t y, int32_t h, uint16_t bearing, const char *distance, const char *direction);
// A card y0 .. y1 - 1 with text wrapped on its lines (at a space when the line has one, else at any character), as
// many as fit; the rest left out
void note_card_draw(int32_t y0, int32_t y1, const char *text);
// The scan's card (channel and VFO screens, instead of the TX frequency): its colour edge and title, an arrow after
// the title (the direction), the keys' hint under it after up / down marks, a text on the right of the title line, the
// time left of a pause along its foot. Lower than 40 px: the title line only
typedef struct {
    theme_colour_t colour; // the edge and the title
    const char *title;
    int8_t arrow;       // after the title: 1 up, -1 down, 0 none
    const char *hint;   // NULL: none
    const char *right;  // NULL: none
    int16_t bar;        // the time left, 0 - 1000; -1: none
} scan_card_t;
void scan_card_draw(int32_t y, int32_t h, const scan_card_t *card);
// A chip (a rounded label on a tint of colour) at x, y; strong: the text (and icon) in colour, else in the label
// colour. Returns the x after it and its gap. icon: ICONS_COUNT for none
int32_t chip_draw(int32_t x, int32_t y, const char *text, const font_t *font, theme_colour_t colour, bool strong);
int32_t chip_draw_icon(int32_t x, int32_t y, icons_id_t icon, const char *text, const font_t *font,
                       theme_colour_t colour, bool strong);
int32_t chip_width(icons_id_t icon, const char *text, const font_t *font); // without the gap after it
// A row of chips (the channel and VFO screens' talk group, tone, squelch, code): left to right from x, a chip that
// doesn't fit the width after the one before on the next line (CHIP_ROW_PITCH lower); a chip wider than the width alone
// on its line, its text cut with "..."
#define CHIP_ROW_MAX   4
#define CHIP_ROW_PITCH (WIDGET_CHIP_HEIGHT + 4)
typedef struct {
    icons_id_t icon; // ICONS_COUNT: none
    const char *text;
    theme_colour_t colour;
    bool strong; // as chip_draw()
} chip_t;
typedef struct {
    chip_t chip[CHIP_ROW_MAX];
    uint8_t count;
} chip_row_t;
void chip_row_add(chip_row_t *row, icons_id_t icon, const char *text, theme_colour_t colour, bool strong);
int chip_row_lines(const chip_row_t *row, const font_t *font, int32_t width); // 0: no chip
void chip_row_draw(const chip_row_t *row, int32_t x, int32_t y, int32_t width, const font_t *font);
// A mode's name (codeplug_mode_name()) on a box of the accent colour, small corners as the chips', as wide for every
// mode (what follows it doesn't move when it changes): the bottom bar, the dual watch. Returns the x after it
int32_t mode_box_draw(int32_t x, int32_t y, int32_t h, const char *mode, const font_t *font);
int32_t mode_box_width(const font_t *font);
// A switch, on (the receive colour, the knob right) or off (dim, the knob left), right aligned at right from y; returns
// its left x
#define SWITCH_WIDTH  34
#define SWITCH_HEIGHT 18
int32_t switch_draw(int32_t right, int32_t y, bool on);
// A bool's value as a switch: 1 On, 0 Off (text(TEXT_ON / TEXT_OFF)), -1 another one (N/A ...: shown as text)
int switch_value(const char *value);
// A band of the screen's full width in colour: a lighter top (the status bar) or a darker bottom (the bottom bars)
void band_draw(int32_t y, int32_t h, uint16_t colour, bool lighter_top);
// An icon white on a rounded tile of its own colour (the menus, the titles); returns the x after it
int32_t tile_draw(int32_t x, int32_t y, int32_t w, int32_t h, int32_t radius, icons_id_t icon);

// ---- Bars (bars.c): at the top of a screen the status bar or a title, at the bottom the mode's bar or the soft
// keys. The screens say what is on them, bars.c where and how ----
typedef enum {
    BARS_IDLE = 0,
    BARS_RECEIVING,   // green line and signal
    BARS_TRANSMITTING, // red bar
    BARS_WARNING       // the warning colour: a transmission refused, timed out
} bars_state_t;

typedef struct {
    bars_state_t state;
    const char *item1;  // e.g. "TS1", "DMO"; NULL: none
    const char *item2;  // e.g. "CC1"
    bool item1_bold;
    bool scanning;
    bool has_icon;   // an icon after the items (the FM radio's stereo)
    icons_id_t icon;
} bars_status_t;

// From the services: the time on the left (once the clock is set), the battery and its percentage on the right (the
// percentage left out when that alone makes room for item2)
void bars_draw_status(const bars_status_t *data);
// The keypad locked (lock_screen.c): a padlock on every status bar, amber (left of the GPS pin) while it is
void bars_set_locked(bool locked);
// A title bar instead of the status bar: the title (after the icon of the menu item that opened the screen,
// ui_title_icon()), the position on the right, e.g. "4/9" (NULL: none)
void bars_draw_title(const char *title, const char *position);

// The mode's bar (the home screens' bottom): the mode on a box of the accent colour (one width for all), then items
typedef struct {
    const char *mode;  // "DMR", "FM"
    const char *item1; // e.g. "5W"
    const char *item2; // e.g. "12.5K"
    const char *right; // right aligned, e.g. "DMO"; NULL: none
    bool item2_fixed;  // item2 where the widest power label ends, whatever item1 is (it doesn't move with it)
} bars_mode_t;

void bars_draw_mode(const bars_mode_t *data);
// The power levels of the MD-UV380 platform (settings.tx_power_level 0 - 9, 9: user power "+W-")
const char *bars_power_label(int level);

// The soft keys' bar instead: what the left (Menu / OK) and right (Home / Back) keys do here
void bars_draw_keys(const char *left, const char *right); // NULL: nothing for that key
// The hint bar (rows WIDGET_HINT_BAR_TOP ..): up to three keys and what they do, on the left, in the middle and on the
// right (NULL, or a NULL action: nothing there). bars_draw_keys() is the menu key on the left and the back key on the
// right
typedef enum {
    BARS_KEY_ARROWS = 0, // the four arrows' mark
    BARS_KEY_KNOB,       // the knob's mark
    BARS_KEY_MENU,       // the menu key (left)
    BARS_KEY_BACK,       // the back key (right)
    BARS_KEY_ARROWS_KNOB, // the arrows' mark and the knob's: the arrows lit and the knob do the same thing
    BARS_KEY_PTT          // the PTT, by name (the SSTV page: it sends the image)
} bars_key_t;
// The arrows lit in the arrows' mark (bars_hint_t.arrows): the others dim; none given: all lit
#define BARS_ARROW_UP    0x01
#define BARS_ARROW_DOWN  0x02
#define BARS_ARROW_LEFT  0x04
#define BARS_ARROW_RIGHT 0x08
typedef struct {
    bars_key_t key;
    const char *action;
    uint8_t arrows; // BARS_KEY_ARROWS / _KNOB: BARS_ARROW_x of the arrows that do it; 0: all
} bars_hint_t;
void bars_draw_hints(const bars_hint_t *left, const bars_hint_t *middle, const bars_hint_t *right);
// Or a message across it, centred, in colour (the CPS: keep the cable in)
void bars_draw_message(const char *message, theme_colour_t colour);

// ---- Channel panel: zone, channel name, frequency, and a line with an icon (talk group, tone) ----
#define CHANNEL_PANEL_RECENT 2 // the last heard callers shown under the line

typedef struct {
    const char *zone; // e.g. "All Channels  12"
    const char *name;
    uint8_t removed; // CHANNEL_PANEL_x rows left out (an option hides them): their room goes to the name
    const char *frequency;    // receive, e.g. "438.50000" ("MHz" and the RX label drawn after)
    const char *tx_frequency; // transmit, e.g. "433.50000"; NULL: no line, its room to the others (receive only, #648)
    const scan_card_t *scan;  // the scan's card in the transmit frequency's place; NULL: none
    icons_id_t line_icon;  // ICONS_COUNT: none (no line either, unless line_right)
    const char *line_text;
    const char *line_detail; // after line_text, in the label colour; NULL: none
    const char *line_right;  // right aligned on the line, in the label colour (P25: the NAC); NULL: none
    bool line_right_squelch; // line_right is the squelch: ICONS_SQUELCH before it
    bool line_right_monitor; // and the monitor is on (#313): ICONS_SOUND instead, both in the warning colour
    const char *line_distance; // the channel from us ("12.3km NE", position.c), ICONS_LOCATION chip; NULL: none
    bool own_position;         // the own GPS position row (own_position_draw()), over the recent callers
    const char *recent[CHANNEL_PANEL_RECENT];        // the last heard callers ("EA1ABC John"); NULL: no row
    const char *recent_detail[CHANNEL_PANEL_RECENT]; // after the caller: the talk group or "PC"; NULL: none
    const char *recent_when[CHANNEL_PANEL_RECENT];   // right aligned on the row, e.g. "3 min"
    uint8_t recent_count;                            // rows drawn, 0 .. CHANNEL_PANEL_RECENT
} channel_panel_data_t;

// Rows of the channel panel that can be left out (removed); a row only empty this time (no tone) keeps its room. No
// last heard callers: their room to the receive frequency (a large card), or to the name with the frequencies hidden
#define CHANNEL_PANEL_ZONE        0x01
#define CHANNEL_PANEL_FREQUENCIES 0x02 // RX and TX
#define CHANNEL_PANEL_LINE        0x04 // the separator and the talk group / tone line
#define CHANNEL_PANEL_RECENT_ROWS 0x08
#define CHANNEL_PANEL_POSITION    0x10 // the own GPS position row

void channel_panel_draw(const channel_panel_data_t *data);

// The own GPS position (Display options -> My position, #681) as the home and transmit screens show it: degrees,
// minutes and seconds ("34°36'13\"S 58°22'54\"W", true), else "GPS --" (no fix) or "GPS Off" (false); drawn centred
// on the row y .. y + h in the warning colour, in font (17 px when too wide)
#define OWN_POSITION_ROW_H     26 // 20 px
#define OWN_POSITION_ROW_SMALL 21 // 17 px
bool own_position_text(char *out, size_t size);
void own_position_draw(int32_t y, int32_t h, const font_t *font);

// ---- Column layout (layout.c): rows one under the other; the room of those left out goes to the one that grows ----
typedef struct {
    int16_t height; // its rows; the row that grows: its room when none is left out
    bool removed;   // left out, its room to the row that grows (a row only empty this time keeps it)
    int32_t y;      // set by layout_column(): its top
} layout_row_t;

// Each row under the previous one from top; returns the height of rows[grow]
int32_t layout_column(layout_row_t *rows, int count, int grow, int32_t top);
// The row (and over rows more below it: marks under the text) in the strip drawn (framebuffer.h): its values are worked
// out and drawn only then (the screen is drawn once per strip). A removed row: never
bool layout_row_drawn(const layout_row_t *row, int32_t over);

// Text in a room: the first of the fonts (largest first) it fits with on one line, else in two cut at a space; else
// the first it fits with in two lines cut anywhere; else (lines 0) the last font, one line cut with "..."
#define LAYOUT_TEXT_SIZE 40 // a codeplug name: 16 bytes, 8 hanzi of 3 bytes in UTF-8
typedef struct {
    const font_t *font;
    uint8_t lines;
    char line[2][LAYOUT_TEXT_SIZE];
} layout_text_t;

void layout_text_fit(layout_text_t *fit, const char *text, const font_t *const *fonts, int fonts_count,
                     int32_t width, int32_t height);
// Left at x, centred in rows y .. y + height - 1
void layout_text_draw(const layout_text_t *fit, int32_t x, int32_t y, int32_t width, int32_t height,
                      theme_colour_t colour);
void layout_text(const char *text, const font_t *const *fonts, int fonts_count, int32_t x, int32_t y, int32_t width,
                 int32_t height, theme_colour_t colour); // both

// ---- S meter: S1 - S9, then +10 - +40 dB (the transmit panel, the lists... come with their screens) ----
#define S_METER_HEIGHT         66
#define S_METER_COMPACT_HEIGHT 28 // the reading, a bar and its scale under it

typedef struct {
    bool compact;
    bool active;    // false: the area is cleared
    bool open;      // squelch open (audio): the reading in the receive colour
    int8_t s_units; // 0 to 9
    int8_t over_s9; // dB over S9, 0 to 60
} s_meter_data_t;

// s_units / over_s9 from the receiver's shown signal in dBm (radio_signal_dbm()): S1 at -121 dBm, 6 dB a unit, S9 at
// -73 dBm
void s_meter_set_signal(s_meter_data_t *data, int dbm);
// rows y .. y + (compact ? S_METER_COMPACT_HEIGHT : S_METER_HEIGHT) - 1
void s_meter_draw(int32_t y, const s_meter_data_t *data);
// The bar alone, w x h at x, y, on what is under it (a card: the dual watch's paths)
void s_meter_draw_bar(int32_t x, int32_t y, int32_t w, int32_t h, const s_meter_data_t *data);
// The bar upright, lit from the bottom (the satellite pass: beside the satellite's look)
void s_meter_draw_column(int32_t x, int32_t y, int32_t w, int32_t h, const s_meter_data_t *data);

// ---- List: title bar, rows of a number, a name and a value (menus, settings) ----
#define LIST_VIEW_ROWS       9 // rows on the screen, the selected one in the middle (OpenGD77 menus)
#define LIST_VIEW_ROW_HEIGHT 28 // 9 rows end at 286: the hint bar under them
#define LIST_VIEW_TOP        34

// The menus' font size (Display options, extra_options_font_size()): the list screens (ui/list.c and the screens
// that draw with list_view_draw_row_shown()) show fewer, taller rows of a larger font, the same screenful:
// Normal (17 px, 9 rows of 28) or Large (20 px, 7 of 36)
int32_t list_view_rows_shown(void);
int32_t list_view_row_height_shown(void);
const font_t *list_view_font_shown(void);       // the size's font
const font_t *list_view_small_font_shown(void); // one size smaller (a long name or value is cut in it)

#define LIST_VIEW_ROWS2       5 // two-line rows (e.g. last heard) between the title and the soft keys
#define LIST_VIEW_ROW2_HEIGHT 44

typedef struct {
    icons_id_t icon; // ICONS_COUNT: none
    const char *name;
    const char *value; // right aligned; NULL: none
    bool selected;
    bool dimmed;     // e.g. an option that isn't available
    const char *sub; // two-line rows: the second line, in the label colour; NULL: none
    int16_t cursor;  // text entry in the value: 1 + byte index of the character above the underline (after the
                     // text when it is the length); 0: no cursor
    bool small_value; // the value a size smaller (a list of long values: key combinations)
    bool swatch;     // a colour box on the right (after the value): a frame, filled by list_view_fill_swatch()
    bool adjustable; // LEFT / RIGHT and the knob change the value (the hint bar says so: the list's own)
    bool is_bool;    // the value is a bool variable's: shown as a switch while it is On or Off (not N/A ...)
    uint8_t number;  // shown before the name (the digit keys jump to it: list_digit_jump()); 0: none
} list_view_row_t;

void list_view_draw_row(int32_t row, const list_view_row_t *data);  // row 0 (top) .. LIST_VIEW_ROWS - 1
// The same at the chosen font size (above): row 0 .. list_view_rows_shown() - 1 (the menu lists)
void list_view_draw_row_shown(int32_t row, const list_view_row_t *data);
// The same row at y (rows y .. y + LIST_VIEW_ROW_HEIGHT - 1) on a screen of its own layout; separator: the line under
void list_view_draw_row_at(int32_t y, const list_view_row_t *data, bool separator);
// The swatch of a row in any colour (native format), drawn after the row
void list_view_fill_swatch(int32_t row, uint16_t colour);
// Two-line row: name, sub under it, value right aligned on the middle; rows y .. y + LIST_VIEW_ROW2_HEIGHT - 1
// (under the title: y = LIST_VIEW_TOP + (row * LIST_VIEW_ROW2_HEIGHT), row 0 .. LIST_VIEW_ROWS2 - 1)
void list_view_draw_row2(int32_t y, const list_view_row_t *data);
// Text under the title (results, confirmations, empty list): up to two lines, left aligned; NULL: no line
void list_view_draw_text(const char *line1, const char *line2, theme_colour_t colour);

// ---- Grid view (grid_view.c): tiles of a label over a value, GRID_VIEW_COLUMNS a row, GRID_VIEW_ROWS rows shown ----
#define GRID_VIEW_COLUMNS     3
#define GRID_VIEW_ROWS        4
#define GRID_VIEW_TILE_HEIGHT 51 // a label over a value: both 17 px in Chinese
#define GRID_VIEW_LEFT        3
#define GRID_VIEW_WIDTH       234 // the tiles' and the boxes' over them (GRID_VIEW_COLUMNS tiles of 76 px, 3 px apart)

typedef struct {
    const char *label;
    const char *value; // NULL: none
    bool selected;
    bool dimmed;
    bool is_bool;   // the value is a bool variable's: a switch while it is On or Off
    bool is_action; // the menu key does something (a chevron after the value)
} grid_view_cell_t;

// The first row shown with row (0 ..) of rows selected, first shown before: it scrolls only when row is out of view
int grid_view_first_row(int first, int row, int rows);
// Where a tile goes: at row (of those shown), column, span columns wide, in the grid starting at y top
void grid_view_place(int32_t top, int row, int column, int span, int32_t *x, int32_t *y, int32_t *w);
// A tile there
void grid_view_draw_cell(int32_t x, int32_t y, int32_t w, const grid_view_cell_t *cell);
// A box as a tile's (the frequency cards over the grid): the card's face, selected: tinted toward the accent colour
// in an accent frame
void grid_view_draw_box(int32_t x, int32_t y, int32_t w, int32_t h, bool selected);
// Under the tiles: up and down marks, lit when there are rows that way (none when all the rows are shown)
void grid_view_draw_scroll(int32_t top, int first_row, int rows);

// ---- Digit entry: a number typed on the keypad, large (docs/manual number-entry.png) ----
#define DIGIT_ENTRY_MAX 8

typedef bool (*digit_entry_set_t)(uint32_t value); // true: the number was taken

typedef struct {
    char digits[DIGIT_ENTRY_MAX];
    uint8_t count;      // digits entered, 0: no entry
    uint8_t max;        // the entry is set with this many digits (1 .. DIGIT_ENTRY_MAX)
    uint8_t dot_after;  // digits before the decimal point, 0: no point
    bool zero_fill;     // the value counts the digits not entered as zeros (a frequency)
    bool ok_on_release; // the left key sets on its release (else on its press)
    bool hex;           // hexadecimal: 2 and 3 tapped again within DIGIT_ENTRY_TAP_MS give A B C, D E F (the letters on
                        // the keys); the screen passes its UI_EVENT_TIMER on (the tapped digit taken)
    uint8_t tapping;    // hex: the key being tapped + 1, 0: none
} digit_entry_t;

#define DIGIT_ENTRY_TAP_MS 1000 // as the names' (text_entry.h)

bool digit_entry_active(const digit_entry_t *entry);
void digit_entry_stop(digit_entry_t *entry);
uint32_t digit_entry_value(const digit_entry_t *entry);
// A key: a digit pressed is added (it starts the entry: the caller filters the digits that can't start one); while
// entering, LEFT deletes, the left key or the last digit gives the number to set() (refused: the last digit is taken
// back), the right key's release cancels. hex: a digit tapped on 2 or 3 is taken by the time (UI_EVENT_TIMER), another
// key or the left key; true: handled; false: not one of these keys
bool digit_entry_handle(digit_entry_t *entry, const ui_event_t *ev, digit_entry_set_t set);
// The digits entered, then unlit zeros, the next one underlined; font_roboto44_bold from x, y
void digit_entry_draw(const digit_entry_t *entry, int32_t x, int32_t y);
int32_t digit_entry_draw_font(const digit_entry_t *entry, int32_t x, int32_t y, const font_t *font); // its end x
// A frequency in 10 Hz as MHz with 5 decimals ("438.50000"), without the unit
void digit_entry_format_frequency(uint32_t frequency, char *out, size_t size);

// ---- Frequency text (freq_text.c): a frequency as the radios show it, the digits large, the last ones small ----
typedef struct {
    const font_t *large;
    const font_t *small; // NULL: all large
    uint8_t small_count; // the last characters in small
} freq_style_t;

extern const freq_style_t FREQ_STYLE_VFO;     // "433.50000": "433.500" large, "00" small
extern const freq_style_t FREQ_STYLE_CHANNEL; // "462.66250": "462.662" (30 px), "50" small (the channel screen)
extern const freq_style_t FREQ_STYLE_DUAL_WATCH; // all 17 px: RX and TX on one line of a path's card
#define FREQ_UNIT_FONT (&font_roboto14) // the "MHz" on the frequency cards (12 px was hard to read)
// The width of text's first at characters (where the character at starts)
int32_t freq_text_width(const freq_style_t *style, const char *text, size_t at);
// From x, y the large font's line top (the small on its baseline); returns the x after it
int32_t freq_text_draw(int32_t x, int32_t y, const char *text, const freq_style_t *style, theme_colour_t colour);
// A frequency being typed in that style (digit_entry_draw_font()'s): the digits entered, unlit zeros, the next one
// underlined under the baseline; its end x
int32_t digit_entry_draw_freq(const digit_entry_t *entry, int32_t x, int32_t y, const freq_style_t *style);

#endif /* DM32_WIDGETS_H */
