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

#ifndef DM32_VFO_SCREEN_H
#define DM32_VFO_SCREEN_H

#include <stdbool.h>
#include "ui.h"
#include "codeplug.h"
#include "font.h"
#include "widgets.h"

// The VFO screen (docs/ui-design.md 5.2): the home screen in VFO mode
extern const ui_screen_t vfo_screen;

// settings.initial_menu_number: the home screen at power on (the main firmware's UI_VFO_MODE and UI_CHANNEL_MODE)
#define VFO_SCREEN_MENU_VFO     35
#define VFO_SCREEN_MENU_CHANNEL 36

// The step of a VFO or channel: index (vfo_flag5 >> 4) into the steps (VFO_FREQ_STEP_TABLE); USB and LSB their own
#define VFO_SCREEN_STEPS 9
// in 10 Hz: 2.5 - 50 kHz and 8.33 (RADIO_STEP_8K33), USB / LSB 0.1 - 10 kHz
unsigned vfo_screen_step_of(const codeplug_channel_t *v);
unsigned vfo_screen_step_count(const codeplug_channel_t *v); // the steps its mode offers (USB / LSB: one less)
// frequency moved by steps of the channel's step; 8.33 kHz: from the channel numbers, a frequency between two first
// to the next one that way
uint32_t vfo_screen_step_frequency(const codeplug_channel_t *v, uint32_t frequency, int steps);
void vfo_screen_step_mode_changed(codeplug_channel_t *v, uint8_t old_mode); // to or from USB / LSB: the first step

bool vfo_screen_is_home(void); // VFO mode (else channel mode)
void vfo_screen_show(void);    // makes the VFO screen the home screen and shows it
void vfo_screen_leave(void);   // back to the channel screen as the home screen

// The VFOs in RAM (0: A, 1: B), read from the codeplug at the first use; settings.current_vfo_number is the one in use
int vfo_screen_current(void);
codeplug_channel_t *vfo_screen_vfo(int vfo);
// A VFO changed from outside the VFO screen (the command line's "set vfo="): written at power off
void vfo_screen_mark_changed(int vfo);
void vfo_screen_save(int vfo); // after a change from another screen: written to the codeplug at once
void vfo_screen_set_power(uint8_t power); // Power To All (codeplug_set_all_power()): the VFOs in RAM take it
int vfo_screen_scanning(void);    // 0 no scan, 1 scanning, 2 standing on a signal (the test interface)
void vfo_screen_tone_scan(int type); // the quick menu: the receive tone scanned (0 all, 1 CTCSS, 2 DCS, 3 iDCS)
// The dual watch: a frequency being typed drawn at x, y in font (false: none); typed
bool vfo_screen_draw_entry(int32_t x, int32_t y, const font_t *font);
bool vfo_screen_typing(void); // a frequency being typed
unsigned vfo_screen_step(void); // the step of the VFO in use, 10 Hz units
// The digits the step changes in a frequency drawn at x, y in style (freq_text.h; y the large font's line top): a ^
// under each, rows high, its rows 1, 3, 5 ... pixels wide (green RX, red TX)
void vfo_screen_draw_step_marks(int32_t x, int32_t y, const char *frequency, const freq_style_t *style, unsigned step,
                                bool tx, int rows);
bool vfo_screen_editing_tx(void); // the knob and the keys change the TX frequency (SK2 + UP / DOWN)

#endif
