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
 * OpenDMR, screen: the TG list picker (#460), the key action KEYMAP_TG_LIST of the channel and VFO screens. The RX
 * group lists of the codeplug in a pick list, "None" first; the left key gives the one picked to the screen that
 * opened it (the channel screen: for now, as its other key changes; the VFO: kept, as its other key changes) and
 * goes back.
 */

#include <stdio.h>
#include "codeplug_text.h"
#include "codeplug.h"
#include "list_screen.h"
#include "group_pick.h"

#define NOTICE_MS 1500

static uint8_t numbers[1 + CODEPLUG_RX_GROUPS_MAX]; // 0 (none), then the RX group lists there are
static int count;
static uint8_t current_number;
static void (*picked_fn)(uint8_t number);

static int group_count(void)
{
    return count;
}

static int group_current(void)
{
    for (int i = 0; i < count; i++) {
        if (numbers[i] == current_number) {
            return i;
        }
    }
    return 0;
}

static void group_name(int index, char *buffer, size_t size)
{
    char name[CODEPLUG_NAME_LENGTH];

    if ((index <= 0) || (index >= count)) {
        snprintf(buffer, size, "%s", text(TEXT_NONE));
    } else if (codeplug_rx_group_name(numbers[index], name)) {
        codeplug_text_name(name, CODEPLUG_NAME_LENGTH, buffer, size);
    } else {
        snprintf(buffer, size, "%u", numbers[index]);
    }
}

static void group_picked(int index)
{
    if ((index >= 0) && (index < count) && (picked_fn != NULL)) {
        picked_fn(numbers[index]);
    }
    ui_pop();
}

static const ui_pick_list_t group_list = {
    .title = TEXT_KEY_TG_LIST,
    .icon = ICONS_TALKGROUP,
    .count = group_count,
    .current = group_current,
    .name = group_name,
    .pick = group_picked,
};

bool group_pick_open(uint8_t mode, uint8_t current, void (*picked)(uint8_t number))
{
    if ((mode != CODEPLUG_MODE_DMR) && (mode != CODEPLUG_MODE_P25) && (mode != CODEPLUG_MODE_NXDN)) {
        ui_notify(TEXT_KEY_TG_LIST, TEXT_TG_LIST_DIGITAL_ONLY, UI_NOTICE_INFO, NOTICE_MS);
        return false;
    }
    count = 0;
    numbers[count++] = 0;
    for (int number = 1; number <= CODEPLUG_RX_GROUPS_MAX; number++) {
        if (codeplug_rx_group_in_use(number)) {
            numbers[count++] = (uint8_t)number;
        }
    }
    current_number = current;
    picked_fn = picked;
    ui_push(&pick_list_screen, (void *)&group_list);
    return true;
}
