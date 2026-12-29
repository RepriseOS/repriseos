/* SPDX-License-Identifier: GPL-3.0-only */

/* The ringing alarm as a question page. Apple's controller runs behind the page: it
 * stops the alarm, snoozes it and sets the next one.
 *
 * The selection model looks for the alarm's screen while an alarm rings, and opens it
 * when it is not on the stack. That brings the page back after it closed without an
 * answer, or Apple's own screen when the interface left it undrawn. It opens one screen
 * for all alarms that ring: the texts and the answer are those of the newest. */

#include "apple.h"
#include "runtime/services/ui_timer.h"

/* The time between two looks at a page that is not drawn, and how many it gets. */
enum { STEP_MS = 500, LOOKS = 3 };

enum { MESSAGE, DETAIL, BUTTONS }; /* the views of the template with a source */

enum { ANSWERS = 2 }; /* Dismiss and Snooze, in this order */

static u32 source_in(const void *views, const uint8_t *instance, void *argument)
{
    (void)views;
    u32 wanted = *(const u32 *)argument, texts = 0, sorc;
    u32 template = core_word_at(instance, SsinInstance_template);
    const void *described =
        apple_is_status_bar(template) ? NULL : apple_resource(Resource_View, template);
    struct core_block b;
    for (u32 i = 0; described && i < core_blocks_count(described); i++) {
        if (!core_block_at(described, i, &b))
            continue;
        if (wanted == BUTTONS && b.kind == ViewType_OptionBar &&
            b.bytes >= OptionBarViewDescriptor_source + 4)
            return core_word_at(b.data, OptionBarViewDescriptor_source);
        if (apple_view_text(instance, &b, &sorc) && texts++ == wanted)
            return sorc;
    }
    return 0;
}

static u32 source(void *controller, u32 view)
{
    return controller ? apple_in_layout(apple_layout(controller), source_in, &view) : 0;
}

u32 page_alarm_buttons(const struct frame *f)
{
    return source(f->stock_controller, BUTTONS);
}

/* The alarms that rang when the label was read, and the label of the newest. The screen
 * opens before the service moves the alarm to those, so the first draw or look after
 * that reads it. The title of an event is in the calendar, which a load frees on a task
 * of its own: one read for each alarm. */
static u32 ringing;
static char label[256];

static u32 count_ringing(void)
{
    return RV_FIELD(NATIVE_CALL(AlarmsService_Get)(), AlarmsService_triggered_count,
                    u32);
}

static void read_label(void *controller)
{
    u32 sorc = source(controller, MESSAGE);
    const char *text = sorc ? apple_text(sorc, SourceDestination_Title, -1) : NULL;
    rvx_copy_text(label, sizeof label, text ? text : "");
    ringing = count_ringing();
}

/* The interface that left an alarm undrawn. It gets no other one. */
static const Pkg *failed;

int page_alarm_opens(void *controller)
{
    const Pkg *p = page_interface();
    const struct rvx_trial_calls *trial = rvx_trial_library(0);
    if (!p || p == failed || !trial || trial->on_trial(p) || rv_ui_popup_should_wait())
        return 0;
    if (!source(controller, MESSAGE) || !source(controller, DETAIL) ||
        apple_buttons(source(controller, BUTTONS), 0, NULL) != ANSWERS)
        return 0;
    read_label(controller);
    return 1;
}

static int (*stock_has_screen)(void *navigator, u32 screen);

static struct frame *open_page(void)
{
    for (struct frame *f = rvx_top; f; f = f->parent)
        if (f->page == &page_apple_alarm && !f->leaving && f->ctx.controller)
            return f;
    return NULL;
}

int page_alarm_changed(struct frame *f)
{
    u32 now = count_ringing();
    if (now == ringing)
        return 0;
    if (now) {
        read_label(f->stock_controller);
        page_alarm_shows();
    } else {
        rvx_pop_later(f);
    }
    return 1;
}

/* The page has a screen id of its own. The selection model asks every few seconds. */
static PATCH_ARM int has_screen(void *navigator, u32 screen)
{
    struct frame *f =
        screen == RES_Alarms_Alarm_Clock_Triggered_Screen ? open_page() : NULL;
    if (!f)
        return stock_has_screen(navigator, screen);
    page_alarm_changed(f);
    return 1;
}

static void answer_for_page(void)
{
    if (stock_has_screen)
        return;
    uintptr_t *slot = RV_FIELD(NATIVE_CALL(Navigator_Get)(), 0, uintptr_t *) +
                      Navigator_has_screen_method / 4;
    stock_has_screen = (int (*)(void *, u32))*slot;
    *slot = (uintptr_t)has_screen;
}

/* Of the page in front: the buttons its draw read, and the looks it had. */
static uint8_t read_buttons, looks;

void page_alarm_read(const struct frame *f, u32 index)
{
    if (rvx_drawing == f && index < ANSWERS)
        read_buttons |= (uint8_t)(1u << index);
}

/* Apple's screen opens after it. */
static void give_up(struct frame *f)
{
    failed = f->drawer;
    rvx_pop_later(f);
}

static void look(struct rvx_ui_timer *timer)
{
    struct frame *f = rvx_shown();
    if (!f || f->page != &page_apple_alarm || f->covered || f->ctx.leaving)
        return;
    if (page_alarm_changed(f))
        return;
    if (!looks) {
        /* The label of another alarm can have new characters. */
        page_build_glyphs(f);
        read_buttons = 0;
    } else if (read_buttons == (1u << ANSWERS) - 1) {
        return;
    }
    if (*(const volatile u32 *)ADDR_Lcd_powered_off && looks) {
        rvx_ui_timer_start(timer, STEP_MS);
        return;
    }
    if (looks++ == LOOKS) {
        give_up(f);
        return;
    }
    page_redraw(f);
    rvx_ui_timer_start(timer, STEP_MS);
}

static struct rvx_ui_timer timer = {.fired = look};

void page_alarm_shows(void)
{
    looks = 0;
    rvx_ui_timer_start(&timer, 1);
}

static void opened(const struct context *ctx)
{
    answer_for_page();
    apple_opened(ctx);
    page_alarm_shows();
}

static const char *alarm_message(const struct context *ctx)
{
    void *controller = apple_frame(ctx)->stock_controller;
    if (controller && !ringing && count_ringing())
        read_label(controller);
    return label;
}

static const char *alarm_detail(const struct context *ctx)
{
    u32 sorc = source(apple_frame(ctx)->stock_controller, DETAIL);
    return sorc ? apple_text(sorc, SourceDestination_Title, -1) : NULL;
}

static int select_button(struct frame *f, void *argument)
{
    (void)argument;
    return page_run_event(f->stock_controller, NULL, 1) == RV_OK;
}

static int chosen(const struct context *ctx, u32 index)
{
    struct frame *f = apple_frame(ctx);
    if (!f->stock_controller)
        return 1;
    f->selected = index;
    if (!apple_answer(f, select_button, NULL))
        give_up(f);
    return 0;
}

const struct screen page_apple_alarm = {
    .id = "alarm",
    .title_text = apple_title,
    .kind = RV_SCREEN_KIND_DIALOG,
    .opened = opened,
    .closed = apple_closed,
    .dialog = {.message_text = alarm_message,
               .detail_text = alarm_detail,
               .chosen = chosen},
};
