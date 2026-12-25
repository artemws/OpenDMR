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
 * OpenDMR, screens: the RX group lists (TG lists) edited on the radio (#538). Contacts > TG lists: the lists of the
 * codeplug; the left key opens one: "Add contact" first, then its talk groups. "Add contact" shows the group call
 * contacts, the one picked goes to the end of the list; a talk group of the list, picked, is removed after a question.
 * Each change is written to the codeplug at once (codeplug_save_rx_group()), as the CPS stores the list.
 */

#include <stdio.h>
#include "codeplug_text.h"
#include "codeplug.h"
#include "list_screen.h"
#include "message_box.h"
#include "sound.h"
#include "group_lists.h"

#define NOTICE_MS 1500
#define ROW_ADD   0 // the list's first row, its talk groups after it

static uint8_t numbers[CODEPLUG_RX_GROUPS_MAX]; // the RX group lists there are
static int count;
static int opened;                // the list open: its position in numbers
static codeplug_rx_group_t group; // the list open (84 bytes: not on the UI task stack)
static codeplug_contact_t contact;
static char box_title[48];
static message_box_t question;

static void contact_value(int index, char *buffer, size_t size)
{
    if (codeplug_get_contact(index, &contact)) {
        snprintf(buffer, size, "%lu", (unsigned long)contact.id);
    } else {
        buffer[0] = '\0';
    }
}

static void contact_name(int index, char *buffer, size_t size)
{
    if (codeplug_get_contact(index, &contact)) {
        codeplug_text_name(contact.name, CODEPLUG_NAME_LENGTH, buffer, size);
    } else {
        snprintf(buffer, size, "%d", index);
    }
}

// ---- Add contact: the group call contacts ----

static int add_count(void)
{
    return codeplug_contact_count(CODEPLUG_CALL_GROUP);
}

static void add_name(int position, char *buffer, size_t size)
{
    contact_name(codeplug_contact_at(position, CODEPLUG_CALL_GROUP), buffer, size);
}

static void add_value(int position, char *buffer, size_t size)
{
    contact_value(codeplug_contact_at(position, CODEPLUG_CALL_GROUP), buffer, size);
}

static void add_picked(int position)
{
    int index = codeplug_contact_at(position, CODEPLUG_CALL_GROUP);

    if (index == 0) {
        return;
    }
    for (int i = 0; i < group.contact_count; i++) {
        if (group.contacts[i] == index) {
            ui_notify(TEXT_IN_TG_LIST, 0, UI_NOTICE_INFO, NOTICE_MS);
            return;
        }
    }
    if (group.contact_count >= CODEPLUG_RX_GROUP_CONTACTS) {
        ui_notify(TEXT_LIST_FULL, 0, UI_NOTICE_INFO, NOTICE_MS);
        return;
    }
    group.contacts[group.contact_count++] = (uint16_t)index;
    if (!codeplug_save_rx_group(numbers[opened], &group)) {
        group.contact_count--;
        ui_key_beep(SOUND_ERROR);
        return;
    }
    ui_pop(); // back to the list, its new talk group last
    *ui_state() = group.contact_count;
}

static const ui_pick_list_t add_list = {
    .title = TEXT_ADD_CONTACT,
    .icon = ICONS_TALKGROUP,
    .count = add_count,
    .name = add_name,
    .value = add_value,
    .pick = add_picked,
    .action = TEXT_ADD,
};

// ---- One list: "Add contact", then its talk groups ----

static int members_count(void)
{
    return 1 + group.contact_count;
}

static void members_name(int row, char *buffer, size_t size)
{
    if (row == ROW_ADD) {
        snprintf(buffer, size, "%s", text(TEXT_ADD_CONTACT));
    } else {
        contact_name(group.contacts[row - 1], buffer, size);
    }
}

static void members_value(int row, char *buffer, size_t size)
{
    if (row == ROW_ADD) {
        snprintf(buffer, size, "%d/%d", group.contact_count, CODEPLUG_RX_GROUP_CONTACTS);
    } else {
        contact_value(group.contacts[row - 1], buffer, size);
    }
}

// The question popped: the list on top again
static void remove_answered(bool yes)
{
    int32_t *selected = ui_state();
    int row = (int)*selected;

    if (!yes || (row <= ROW_ADD) || (row > group.contact_count)) {
        return;
    }
    codeplug_rx_group_t before = group;

    for (int i = row - 1; i < (group.contact_count - 1); i++) {
        group.contacts[i] = group.contacts[i + 1];
    }
    group.contact_count--;
    if (!codeplug_save_rx_group(numbers[opened], &group)) {
        group = before;
        ui_key_beep(SOUND_ERROR);
        return;
    }
    if (*selected > group.contact_count) {
        *selected = group.contact_count;
    }
}

static void members_picked(int row)
{
    if (row == ROW_ADD) {
        ui_push(&pick_list_screen, (void *)&add_list);
        return;
    }
    if (row > group.contact_count) {
        return;
    }
    contact_name(group.contacts[row - 1], box_title, sizeof(box_title));
    question = (message_box_t){.title = box_title,
                               .line1 = text(TEXT_REMOVE_FROM_LIST_QM),
                               .buttons = MESSAGE_BOX_YES_NO,
                               .answered = remove_answered};
    ui_push(&message_box_screen, &question);
}

static const ui_pick_list_t members_list = {
    .title = TEXT_TG_LISTS,
    .icon = ICONS_COUNT,
    .count = members_count,
    .name = members_name,
    .value = members_value,
    .pick = members_picked,
};

// ---- The lists ----

static int lists_count(void)
{
    return count;
}

// Called first when the list opens (pick_enter()): the lists read again, a change by the CPS seen
static int lists_current(void)
{
    count = 0;
    for (int number = 1; number <= CODEPLUG_RX_GROUPS_MAX; number++) {
        if (codeplug_get_rx_group(number, &group)) {
            numbers[count++] = (uint8_t)number;
        }
    }
    return (opened < count) ? opened : 0;
}

static void lists_name(int position, char *buffer, size_t size)
{
    static codeplug_rx_group_t shown;

    if ((position >= 0) && (position < count) && codeplug_get_rx_group(numbers[position], &shown)) {
        codeplug_text_name(shown.name, CODEPLUG_NAME_LENGTH, buffer, size);
    } else {
        buffer[0] = '\0';
    }
}

static void lists_value(int position, char *buffer, size_t size)
{
    static codeplug_rx_group_t shown;

    if ((position >= 0) && (position < count) && codeplug_get_rx_group(numbers[position], &shown)) {
        snprintf(buffer, size, "%d", shown.contact_count);
    } else {
        buffer[0] = '\0';
    }
}

static void lists_picked(int position)
{
    if ((position < 0) || (position >= count) || !codeplug_get_rx_group(numbers[position], &group)) {
        ui_key_beep(SOUND_ERROR);
        return;
    }
    opened = position;
    ui_push(&pick_list_screen, (void *)&members_list);
}

const ui_pick_list_t group_lists = {
    .title = TEXT_TG_LISTS,
    .icon = ICONS_TALKGROUP,
    .count = lists_count,
    .current = lists_current,
    .name = lists_name,
    .value = lists_value,
    .pick = lists_picked,
};
