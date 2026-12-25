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

#ifndef DM32_OPTIONS_H
#define DM32_OPTIONS_H

#include "list_screen.h"

// The Options submenus (docs/ui-design.md 5.6), each in its own file; menus.c opens them from the Options list
extern const ui_list_t general_options; // general_options.c
extern const ui_list_t radio_options;   // radio_options.c
extern const ui_list_t sound_options;   // sound_options.c
extern const ui_list_t aprs_options;    // aprs_options.c
// The main menu's APRS (aprs_options.c): its rows by these names (the quick keys keep the settings)
enum { APRS_MENU_STATIONS, APRS_MENU_SEND_NOW, APRS_MENU_OPTIONS, APRS_MENU_ITEMS };
extern const ui_item_t aprs_menu_items[APRS_MENU_ITEMS];
extern const ui_list_t aprs_menu;

// Items shared with the scan page's menu (vfo_screen.c): the scan mode and delay (radio_options.c)
extern const ui_choice_t options_scan_mode;
extern const ui_number_t options_scan_delay;

#endif
