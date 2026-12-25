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
 * OpenDMR, UI framework: event queue, UI task, screen stack, timer (docs/ui-design.md 6).
 */

#include "FreeRTOS.h"
#include "task.h"
#include <string.h>
#include "queue.h"
#include "framebuffer.h"
#include "theme.h"
#include "systime.h"
#include "util.h"
#include "sound.h"
#include "radio.h"
#include "ui.h"
#include "widgets.h"

#define STACK_DEPTH      8
#define QUEUE_LENGTH     16
#define UI_TASK_PRIORITY 2

static StaticTask_t task_tcb;
static StackType_t task_stack[1536];
static StaticQueue_t queue_buffer;
static uint8_t queue_storage[QUEUE_LENGTH * sizeof(ui_event_t)];
static QueueHandle_t queue = NULL;

typedef struct {
    const ui_screen_t *screen;
    void *arg;     // given to ui_push(), kept for the level
    int32_t state; // the screen's own value for this level (e.g. the selected row of a list)
    uint8_t icon;  // of the menu item that opened it, on its title (ui_push_titled()); UI_NO_ICON: none
} level_t;

static level_t stack[STACK_DEPTH];
static int depth = 0;
static bool removing = false; // in leave(): the level is taken off (ui_removing()), not covered
static bool redraw = false;
static bool redraw_now = false; // a key or the knob changed the screen: drawn without waiting
static uint32_t frame_ms;         // the last frame's start (systime_get_ms())
#define UI_FRAME_MIN_MS 50      // between frames drawn for anything but a key: 20 a second at most

static const int16_t *key_beep = SOUND_KEY; // the next key beep (nextKeyBeepMelody, ui_key_beep()), then back to it

static bool timer_running = false;
static uint32_t timer_due_ms;

static struct {
    bool showing;
    text_id_t line1;
    text_id_t line2;
    ui_notice_kind_t kind;
    uint32_t due_ms;
    int swallowed_key; // the key that closed it: its long, repeat and release are taken too; -1: none
} notice = {.swallowed_key = -1};

typedef struct {
    char title[UI_BANNER_TEXT_MAX + 1];
    char right[UI_BANNER_TEXT_MAX + 1];
    char line[UI_BANNER_TEXT_MAX + 1];
} banner_text_t;

static struct {
    bool showing;
    uint32_t due_ms;
    banner_text_t text;
} banner;
static banner_text_t banner_asked; // ui_notify_banner()'s, from its task to the UI task's banner

int ui_key_digit(uint8_t key)
{
    // The keypad bits aren't in digit order (keys.h)
    static const int8_t digits[UI_KEY_COUNT] = {
        [UI_KEY_0] = 1, [UI_KEY_1] = 2, [UI_KEY_2] = 3, [UI_KEY_3] = 4, [UI_KEY_4] = 5,
        [UI_KEY_5] = 6, [UI_KEY_6] = 7, [UI_KEY_7] = 8, [UI_KEY_8] = 9, [UI_KEY_9] = 10,
    };

    return (key < UI_KEY_COUNT) ? (digits[key] - 1) : -1;
}

volatile uint32_t ui_post_drops; // events lost: the queue full (over the cable)

// The data events (UI_EVENT_DATA) merged: one in the queue at a time, the UI_DATA_x of the others added to it until the
// UI task takes it. The dual watch's signal changes came faster than the screens were drawn: the queue stayed full and
// the keys were lost
static uint16_t data_what;   // UI_DATA_x posted since the one in the queue was taken
static bool data_queued = false; // a data event in the queue

bool ui_post(const ui_event_t *ev)
{
    if (ev->type == UI_EVENT_DATA) {
        taskENTER_CRITICAL();
        bool queued = data_queued;

        data_what |= ev->what;
        data_queued = true;
        taskEXIT_CRITICAL();
        if (queued) {
            return true;
        }
    }

    bool ok = queue && (xQueueSend(queue, ev, 0) == pdTRUE);

    if (!ok) {
        ui_post_drops++;
        if (ev->type == UI_EVENT_DATA) {
            taskENTER_CRITICAL();
            data_queued = false; // its UI_DATA_x stay for the next one
            taskEXIT_CRITICAL();
        }
    }
    return ok;
}

bool ui_post_from_isr(const ui_event_t *ev)
{
    BaseType_t woken = pdFALSE;
    bool ok = queue && (xQueueSendFromISR(queue, ev, &woken) == pdTRUE);

    portYIELD_FROM_ISR(woken);
    return ok;
}

static const ui_screen_t *top(void)
{
    return (depth > 0) ? stack[depth - 1].screen : NULL;
}

static void leave_top(void)
{
    if (top() && top()->leave) {
        top()->leave();
    }
    timer_running = false;
}

static void remove_top(void)
{
    removing = true;
    leave_top();
    removing = false;
}

bool ui_removing(void)
{
    return removing;
}

static void enter_top(void *arg)
{
    if (top() && top()->enter) {
        top()->enter(arg);
    }
    redraw = true;
}

void ui_push(const ui_screen_t *screen, void *arg)
{
    ui_push_titled(screen, arg, UI_NO_ICON);
}

void ui_push_titled(const ui_screen_t *screen, void *arg, uint8_t icon)
{
    if (depth >= STACK_DEPTH) {
        return;
    }
    leave_top();
    stack[depth].screen = screen;
    stack[depth].arg = arg;
    stack[depth].state = 0;
    stack[depth].icon = icon;
    depth++;
    enter_top(arg);
}

void ui_pop(void)
{
    if (depth <= 1) {
        return; // the home screen stays
    }
    remove_top();
    depth--;
    enter_top(NULL);
}

void ui_replace(const ui_screen_t *screen, void *arg)
{
    remove_top();
    if (depth == 0) {
        depth = 1;
    }
    stack[depth - 1].screen = screen; // the level's icon kept: the same item's screens one after the other
    stack[depth - 1].arg = arg;
    stack[depth - 1].state = 0;
    enter_top(arg);
}

void ui_home(void)
{
    if (depth <= 1) {
        return;
    }
    while (depth > 1) { // each level left as it is taken off, a covered one again
        remove_top();
        depth--;
    }
    enter_top(NULL);
}

bool ui_under(bool (*fn)(void *arg), void *arg, bool (*keep)(void))
{
    if (depth < 2) {
        return false;
    }
    level_t taken = stack[depth - 1];

    leave_top();
    depth--;

    const ui_screen_t *under = top();
    int at = depth;

    if (fn(arg)) {
        redraw = true;
    }
    if ((depth == at) && (top() == under) && (!keep || keep())) {
        stack[depth++] = taken;
        redraw = true;
        return true;
    }
    return false;
}

static bool handle_top(void *arg)
{
    return top()->handle && top()->handle((const ui_event_t *)arg);
}

bool ui_handle_under(const ui_event_t *ev, bool (*keep)(void))
{
    return ui_under(handle_top, (void *)ev, keep);
}

const ui_screen_t *ui_top_screen(void)
{
    return (depth > 0) ? stack[depth - 1].screen : NULL;
}

void *ui_arg(void)
{
    return (depth > 0) ? stack[depth - 1].arg : NULL;
}

uint8_t ui_title_icon(void)
{
    return (depth > 0) ? stack[depth - 1].icon : UI_NO_ICON;
}

int32_t *ui_state(void)
{
    static int32_t none;

    return (depth > 0) ? &stack[depth - 1].state : &none;
}

void ui_key_beep(const int16_t *melody)
{
    key_beep = melody;
}

void ui_tune(void)
{
    for (int i = depth - 1; i >= 0; i--) {
        const codeplug_channel_t *channel =
            stack[i].screen->channel ? stack[i].screen->channel() : UI_CHANNEL_UNDER;

        if (channel == UI_CHANNEL_KEPT) {
            return;
        }
        if (channel != UI_CHANNEL_UNDER) {
            radio_set_channel(channel);
            return;
        }
    }
}

void ui_redraw(void)
{
    redraw = true;
}

void ui_timer_start(uint32_t ms)
{
    timer_due_ms = systime_get_ms() + ms;
    timer_running = true;
}

void ui_timer_stop(void)
{
    timer_running = false;
}

// ui_notify_text()'s line, from its task to the UI task's notice (a second one before the first is shown: its text)
#define NOTICE_TEXT ((text_id_t)(TEXT_COUNT + 1))
static char notice_text_asked[UI_NOTICE_TEXT_MAX + 1];
static char notice_text[UI_NOTICE_TEXT_MAX + 1];

bool ui_notify_text(text_id_t line1, const char *line2, ui_notice_kind_t kind, uint32_t ms)
{
    taskENTER_CRITICAL();
    strncpy(notice_text_asked, line2 ? line2 : "", UI_NOTICE_TEXT_MAX);
    notice_text_asked[UI_NOTICE_TEXT_MAX] = 0;
    taskEXIT_CRITICAL();
    return ui_notify(line1, NOTICE_TEXT, kind, ms);
}

bool ui_notify(text_id_t line1, text_id_t line2, ui_notice_kind_t kind, uint32_t ms)
{
    ui_event_t ev = {.type = UI_EVENT_NOTICE, .key = (uint8_t)kind, .what = (uint16_t)line1, .steps = (int16_t)line2};

    ms = (ms > UI_NOTICE_MS_MAX) ? UI_NOTICE_MS_MAX : ms;
    ev.modifiers = (uint8_t)((ms + 99) / 100);
    return ui_post(&ev);
}

static void banner_copy(char *out, const char *in)
{
    strncpy(out, in ? in : "", UI_BANNER_TEXT_MAX);
    out[UI_BANNER_TEXT_MAX] = 0;
}

bool ui_notify_banner(const char *title, const char *right, const char *line, uint32_t ms, bool open)
{
    ui_event_t ev = {.type = UI_EVENT_BANNER, .key = open};

    taskENTER_CRITICAL();
    banner_copy(banner_asked.title, title);
    banner_copy(banner_asked.right, right);
    banner_copy(banner_asked.line, line);
    taskEXIT_CRITICAL();
    ms = (ms > UI_NOTICE_MS_MAX) ? UI_NOTICE_MS_MAX : ms;
    ev.modifiers = (uint8_t)((ms + 99) / 100);
    return ui_post(&ev);
}

static bool (*banner_action)(const char *title, bool automatic);

void ui_set_banner_action(bool (*action)(const char *title, bool automatic))
{
    banner_action = action;
}

static void (*notice_actions[UI_NOTICE_MAIL + 1])(void);
static text_id_t notice_labels[UI_NOTICE_MAIL + 1];

void ui_set_notice_action(ui_notice_kind_t kind, void (*action)(void), text_id_t label)
{
    if (kind <= UI_NOTICE_MAIL) {
        notice_actions[kind] = action;
        notice_labels[kind] = label;
    }
}

// wait shortened to what is left until due_ms (now on)
static TickType_t wait_until(TickType_t wait, uint32_t due_ms, uint32_t now)
{
    int32_t left = (int32_t)(due_ms - now);
    TickType_t until = (left > 0) ? pdMS_TO_TICKS(left) : 0;

    return (until < wait) ? until : wait;
}

// The notice and the banner closed when their time is up (true: one was)
static bool overlays_expire(uint32_t now)
{
    bool closed = false;

    if (notice.showing && ((int32_t)(notice.due_ms - now) <= 0)) {
        notice.showing = false;
        closed = true;
    }
    if (banner.showing && ((int32_t)(banner.due_ms - now) <= 0)) {
        banner.showing = false;
        closed = true;
    }
    redraw |= closed;
    return closed;
}

// The notice's own events (true: taken): it shows one, or the user's key, knob step or PTT closes it (the PTT goes on
// to the screen, the others are taken with the rest of that press)
static bool notice_event(const ui_event_t *ev)
{
    bool key = (ev->type == UI_EVENT_KEY_PRESS) || (ev->type == UI_EVENT_KEY_LONG) ||
               (ev->type == UI_EVENT_KEY_REPEAT) || (ev->type == UI_EVENT_KEY_RELEASE);

    if (ev->type == UI_EVENT_BANNER) {
        taskENTER_CRITICAL();
        banner.text = banner_asked;
        taskEXIT_CRITICAL();
        redraw = true;
        if (ev->key && banner_action && banner_action(banner.text.title, true)) {
            banner.showing = false; // opened instead
            return true;
        }
        banner.showing = true;
        banner.due_ms = systime_get_ms() + (ev->modifiers * 100u);
        redraw = true;
        return true;
    }
    if (banner.showing && ((ev->type == UI_EVENT_KEY_PRESS) || (ev->type == UI_EVENT_ROTARY))) {
        banner.showing = false; // the event goes on (to the notice, the screen)
        redraw = true;
        if (!notice.showing && (ev->type == UI_EVENT_KEY_PRESS) && (ev->key == UI_KEY_GREEN) && !ev->modifiers &&
            banner_action && banner_action(banner.text.title, false)) {
            notice.swallowed_key = ev->key; // its release too
            return true;
        }
    }
    if (ev->type == UI_EVENT_NOTICE) {
        notice.showing = true;
        notice.line1 = (text_id_t)ev->what;
        notice.line2 = (text_id_t)(uint16_t)ev->steps; // TEXT_COUNT and up: none
        if (notice.line2 == NOTICE_TEXT) {
            taskENTER_CRITICAL();
            memcpy(notice_text, notice_text_asked, sizeof(notice_text));
            taskEXIT_CRITICAL();
        }
        notice.kind = (ui_notice_kind_t)ev->key;
        notice.due_ms = systime_get_ms() + (ev->modifiers * 100u);
        redraw = true;
        return true;
    }
    if (key && (ev->key == notice.swallowed_key)) {
        if (ev->type == UI_EVENT_KEY_RELEASE) {
            notice.swallowed_key = -1;
        }
        return true;
    }
    if (notice.showing && ((ev->type == UI_EVENT_KEY_PRESS) || (ev->type == UI_EVENT_ROTARY))) {
        notice.showing = false;
        redraw = true;
        if ((ev->type == UI_EVENT_KEY_PRESS) && (ev->key == UI_KEY_GREEN) && !ev->modifiers &&
            (notice.kind <= UI_NOTICE_MAIL) && notice_actions[notice.kind]) {
            notice.swallowed_key = ev->key; // its release too
            notice_actions[notice.kind]();
            return true;
        }
        if (ev->type == UI_EVENT_ROTARY) {
            return true;
        }
        if ((ev->key != UI_KEY_PTT) && (ev->what == 0)) { // not the VOX's PTT either
            notice.swallowed_key = ev->key;
            return true;
        }
    }
    return false;
}

// The longest frame and the last one in microseconds (read over the cable): about 4 ms when nothing changed (the
// tiles hashed only), 3 - 4 ms for the transmit timer, a whole screen about 20 ms
volatile uint32_t ui_frame_us[2];
static uint32_t frame_number;
static uint32_t frame_began_ms;

uint32_t ui_frame(void)
{
    return frame_number;
}

uint32_t ui_frame_ms(void)
{
    return frame_began_ms;
}

#define CAPTURE_HOLD_MS 10000 // a screenshot strip waits for the tool at most this long (30 KB at 115200: 3 s)

// A screenshot (tools/debug/fshot.py): the strip asked for stays in the buffer until the tool has read it; returns
// the microseconds it was held (not counted in the frame's time)
static uint32_t capture_hold(int32_t strip)
{
    if (fb_capture_strip != (uint32_t)strip) {
        return 0;
    }
    uint32_t t0 = systime_get_us();

    fb_capture_held = (uint32_t)strip;
    for (uint32_t waited = 0; (fb_capture_strip == (uint32_t)strip) && (waited < CAPTURE_HOLD_MS); waited += 10) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    fb_capture_held = FB_STRIPS;
    return systime_get_us() - t0;
}

// The screen and the notice over it, into the window (framebuffer.h)
static void draw_screen(void)
{
    fb_clear(theme_colour(THEME_COLOUR_BACKGROUND));
    if (top() && top()->draw) {
        top()->draw();
    }
    if (banner.showing) {
        card_banner_draw(banner.text.title, banner.text.right, banner.text.line, banner_action != NULL);
    }
    if (notice.showing) {
        ui_notice_draw(notice.line1, notice.line2, (notice.line2 == NOTICE_TEXT) ? notice_text : NULL, notice.kind);
        if ((notice.kind <= UI_NOTICE_MAIL) && notice_actions[notice.kind]) {
            bars_draw_keys(text(notice_labels[notice.kind]), text(TEXT_UI_CLOSE));
        }
    }
}

// The screen is drawn once with nothing written, to find the tiles that changed, then once per window around them
// (framebuffer.h). The screens' draw() functions only draw, so each call gives the same picture. A screenshot: every
// strip drawn and held for the tool.
static void draw(void)
{
    uint32_t t0 = systime_get_us();
    uint32_t held = 0;

    frame_number++;
    frame_began_ms = systime_get_ms();
    fb_hash_begin();
    draw_screen();
    fb_hash_end();
    if (fb_capture_strip < FB_STRIPS) {
        for (int32_t strip = 0; strip < FB_STRIPS; strip++) {
            fb_strip_begin(strip);
            draw_screen();
            fb_flush();
            held += capture_hold(strip);
        }
    } else {
        while (fb_next_window()) {
            draw_screen();
            fb_flush();
        }
    }

    ui_frame_us[1] = systime_get_us() - t0 - held;
    ui_frame_us[0] = MAX(ui_frame_us[0], ui_frame_us[1]);
}

static const ui_screen_t *start_on_top; // pushed over the home screen when the UI task starts

static bool (*event_hook)(const ui_event_t *ev) = NULL;

void ui_set_event_hook(bool (*hook)(const ui_event_t *ev))
{
    event_hook = hook;
}

static void ui_task(void *arg)
{
    ui_event_t ev;
    bool queue_turn = false; // a timer event just given: the queue first next time (if it has one)

    (void)arg;
    enter_top(NULL);
    if (start_on_top) {
        ui_push(start_on_top, NULL);
    }
    ui_tune();

    for (;;) {
        uint32_t now = systime_get_ms();

        // A key or the knob: drawn at once; anything else (the signal, the battery, a screen's timer) at most every
        // UI_FRAME_MIN_MS, its changes drawn together (a stream of them kept the UI drawing all the time)
        if (redraw && (redraw_now || ((int32_t)(now - frame_ms) >= UI_FRAME_MIN_MS))) {
            redraw = false;
            redraw_now = false;
            frame_ms = now;
            draw();
            now = systime_get_ms();
        }

        TickType_t wait = portMAX_DELAY;

        if (redraw) {
            int32_t left = UI_FRAME_MIN_MS - (int32_t)(now - frame_ms);

            wait = (left > 0) ? pdMS_TO_TICKS(left) : 0;
        }

        if (timer_running) {
            wait = wait_until(wait, timer_due_ms, now);
        }
        if (notice.showing) {
            wait = wait_until(wait, notice.due_ms, now);
        }
        if (banner.showing) {
            wait = wait_until(wait, banner.due_ms, now);
        }

        // the notice's time up, the screen's timer when it is due: looked at before the queue, not only when it times
        // out (see below)
        if (overlays_expire(now)) {
            continue;
        }
        // the screen's timer when it is due and the queue had its turn since the last one: events coming one after
        // the other (a strong signal's UI_DATA_SIGNAL) never left the queue empty for the timer to time out (the dual
        // watch stood still on a DMR signal); the timer each time, the keys never came (a 10 ms timer is due again
        // after each frame drawn). Taken in turns
        bool timer_now = timer_running && !queue_turn && ((int32_t)(timer_due_ms - now) <= 0);

        queue_turn = timer_now;
        if (timer_now) {
            timer_running = false;
            ev.type = UI_EVENT_TIMER;
        } else if (xQueueReceive(queue, &ev, wait) != pdTRUE) {
            now = systime_get_ms();
            overlays_expire(now);
            if (!timer_running || ((int32_t)(timer_due_ms - now) > 0)) {
                continue;
            }
            timer_running = false;
            ev.type = UI_EVENT_TIMER;
        }
        if (ev.type == UI_EVENT_DATA) {
            taskENTER_CRITICAL();
            ev.what = data_what; // with those merged into it (ui_post())
            data_what = 0;
            data_queued = false;
            taskEXIT_CRITICAL();
        }
        if (notice_event(&ev)) {
            continue;
        }

        // The event changes the screens' data, or the screens: then the radio on the channel they make now (once,
        // after the screen and anything it pushed, popped or replaced are done)
        if (event_hook && event_hook(&ev)) {
            ui_tune();
            continue;
        }
        if (top() && top()->handle && top()->handle(&ev)) {
            redraw = true;
        }
        if ((ev.type == UI_EVENT_KEY_PRESS) || (ev.type == UI_EVENT_KEY_LONG) || (ev.type == UI_EVENT_KEY_REPEAT) ||
            (ev.type == UI_EVENT_KEY_RELEASE) || (ev.type == UI_EVENT_ROTARY)) {
            redraw_now = redraw; // what the key changed shown at once
        }
        ui_tune();
        // The key beep after the screen handled the key (keyBeepHandler()): on a release (a short press), a long
        // press or a step of the knob, not for the PTT. A screen may have set another one (ui_key_beep()), on the
        // press or now; it plays once, then the key beep is back. NULL: none for this key.
        if ((((ev.type == UI_EVENT_KEY_RELEASE) && !ev.long_press) || (ev.type == UI_EVENT_KEY_LONG) ||
             (ev.type == UI_EVENT_ROTARY)) &&
            (ev.key != UI_KEY_PTT)) {
            if (key_beep) {
                sound_play(((ev.type == UI_EVENT_KEY_LONG) && (key_beep == SOUND_KEY)) ? SOUND_KEY_LONG : key_beep);
            }
            key_beep = SOUND_KEY;
        }
    }
}

void ui_start(const ui_screen_t *home, const ui_screen_t *on_top)
{
    start_on_top = on_top;
    stack[0].screen = home;
    stack[0].arg = NULL;
    stack[0].state = 0;
    depth = 1;
    queue = xQueueCreateStatic(QUEUE_LENGTH, sizeof(ui_event_t), queue_storage, &queue_buffer);
    xTaskCreateStatic(ui_task, "ui", sizeof(task_stack) / sizeof(task_stack[0]), NULL, UI_TASK_PRIORITY, task_stack,
                      &task_tcb);
}
