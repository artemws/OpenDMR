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
 * OpenDMR, screen: D-STAR's YOUR picked from a list (dstar_your.h). A reflector command is YOUR with the command in
 * its 8th character: "       U" unlinks, "       I" asks for the link state, "       E" echoes the call back; a
 * contact "REF001CL" links module C of REF001 (the CPS's contacts).
 */

#include <stdio.h>
#include <string.h>
#include "ui.h"
#include "text.h"
#include "dstar_lists.h"
#include "dstar_radio.h"
#include "dstar_your.h"

typedef struct {
    text_id_t name;
    const char *your;
} command_t;

static const command_t commands[] = {
    {TEXT_DSTAR_UNLINK, "       U"},
    {TEXT_DSTAR_INFO, "       I"},
    {TEXT_DSTAR_ECHO, "       E"},
};

#define COMMANDS ((int)(sizeof(commands) / sizeof(commands[0])))

static int contacts; // counted when the list opens (current()), read from the flash

static int count(void)
{
    return 1 + contacts + COMMANDS;
}

// The YOUR of a row into your (9); its name into name (may be NULL)
static void row(int index, char *name, size_t size, char your[9])
{
    char contact[17];

    if (index == 0) {
        snprintf(your, 9, "CQCQCQ");
        if (name) {
            snprintf(name, size, "CQCQCQ");
        }
    } else if (index <= contacts) {
        if (!dstar_contact_get(index - 1, contact, your)) {
            contact[0] = your[0] = '\0';
        }
        if (name) {
            snprintf(name, size, "%s", contact[0] ? contact : your);
        }
    } else {
        const command_t *c = &commands[index - 1 - contacts];

        snprintf(your, 9, "%s", c->your);
        if (name) {
            snprintf(name, size, "%s", text(c->name));
        }
    }
}

static int current(void)
{
    const char *now = dstar_radio_your();
    char your[9];

    contacts = dstar_contact_count();
    for (int i = 0; i < count(); i++) {
        row(i, NULL, 0, your);
        if (strcmp(your, now) == 0) {
            return i;
        }
    }
    return 0;
}

static void name(int index, char *buffer, size_t size)
{
    char your[9];

    row(index, buffer, size, your);
}

static void value(int index, char *buffer, size_t size)
{
    char your[9];

    row(index, NULL, 0, your);
    snprintf(buffer, size, "%s", (index > contacts) ? &your[7] : your); // a command: its letter
}

static void pick(int index)
{
    char your[9];

    row(index, NULL, 0, your);
    dstar_radio_set_your(your);
    ui_pop();
}

const ui_pick_list_t dstar_your_list = {
    .title = TEXT_DSTAR_YOUR,
    .icon = ICONS_COUNT,
    .count = count,
    .current = current,
    .name = name,
    .value = value,
    .pick = pick,
};
