/* SPDX-License-Identifier: GPL-3.0-only */
/* The ringing alarm as a page: when it opens, its texts and buttons, what Apple's
 * controller finds highlighted, and the way back to Apple's screen. */
#define main apple_pages
#include "rvx_apple_pages.c"
#undef main

enum { ALARM = RES_Alarms_Alarm_Clock_Triggered_Screen, ALARM_VIEWS = 0xa00 };

static struct list described;
static uint8_t alarm_views[4][VIEW_BYTES];

static void alarm_resources(void)
{
    static u32 entry[1] = {0xa01}, instance[2][SsinInstance_flags / 4 + 1];
    static struct list layout = {1, {{0, 4, entry}}}, instances;
    SOURCE(dismiss, SourceDestination_Title, Service_String, 42);
    SOURCE(snooze, SourceDestination_Title, Service_String, 43);
    static struct list answers;
    instance[0][SsinInstance_template / 4] = RES_StatusBar_Template;
    instance[1][SsinInstance_template / 4] = ALARM_VIEWS;
    instances = (struct list){
        2,
        {{0, sizeof instance[0], instance[0]}, {0, sizeof instance[1], instance[1]}}};
    answers = (struct list){2, {{0, 12, dismiss}, {0, 12, snooze}}};
    /* The first view of the template is no text. */
    described = (struct list){
        4,
        {{ViewType_Image, VIEW_BYTES, alarm_views[0]},
         {ViewType_Text, VIEW_BYTES, text_view(alarm_views[1], 1, 5, 0xa11, 60)},
         {ViewType_Text, VIEW_BYTES, text_view(alarm_views[2], 2, 5, 0xa12, 90)},
         {ViewType_OptionBar, VIEW_BYTES, alarm_views[3]}}};
    const u32 bar = 0xa13;
    memcpy(alarm_views[3] + ViewDescriptor_options_bytes, &bar, 4);
    source_of(0xa11, PLAIN, 40);
    source_of(0xa12, PLAIN, 41);
    put(Resource_SORC, 0xa13, &answers);
    put(Resource_SLyt, 0xa00, &layout);
    put(Resource_SSin, 0xa01, &instances);
    put(Resource_View, ALARM_VIEWS, &described);
    screen(ALARM, 0xa00);
}

/* Each reason to leave the alarm to Apple. */
static void test_opens(void)
{
    static Pkg interface;
    assert(!page_apple_screen(&apple)); /* nobody draws */
    drawer = &interface;
    assert(!page_apple_screen(&apple)); /* on trial */
    tried = 0;
    assert(page_apple_screen(&apple) == &page_apple_alarm);
    waits = 1; /* a game, a video, a lock */
    assert(!page_apple_screen(&apple));
    waits = 0;
    for (u32 i = 1; i < 4; i++) {
        u32 kind = described.block[i].kind;
        described.block[i].kind = ViewType_Image; /* a view is missing */
        assert(!page_apple_screen(&apple));
        described.block[i].kind = kind;
    }
    screen(RES_Alarms_Alarm_Triggered_Screen, 0xa00);
    assert(!page_apple_screen(&apple));
    screen(ALARM, 0xa00);
    assert(page_apple_screen(&apple) == &page_apple_alarm);
}

static u32 asked_stack;

static int stock_stack(void *n, u32 id)
{
    assert(n == navigator);
    asked_stack = id;
    return 0;
}

static int on_stack(u32 id)
{
    uintptr_t *slots = RV_FIELD(navigator, 0, uintptr_t *);
    asked_stack = 0;
    return ((int (*)(void *, u32))slots[Navigator_has_screen_method / 4])(navigator,
                                                                          id);
}

static void open_alarm(void)
{
    page.page = &page_apple_alarm;
    page.selected = 0;
    opens = 1;
    page_apple_alarm.opened(&page.ctx);
}

static void test_page(void)
{
    static uintptr_t navigator_methods[Navigator_has_screen_method / 4 + 1];
    navigator_methods[Navigator_has_screen_method / 4] = (uintptr_t)stock_stack;
    RV_FIELD(navigator, 0, uintptr_t *) = navigator_methods;
    page.drawer = (Pkg *)drawer;
    const struct context *ctx = &page.ctx;

    open_alarm();
    assert(!page.selected && starts == 1); /* Dismiss, as on Apple's screen */
    assert(!strcmp(page_apple_alarm.dialog.message_text(ctx), "m40"));
    assert(!strcmp(page_apple_alarm.dialog.detail_text(ctx), "m41"));
    assert(page_count(&page) == 2);
    assert(!strcmp(page_question_button(&page, 0), "s42") &&
           !strcmp(page_question_button(&page, 1), "s43"));

    /* Apple finds its screen on the stack while the page is there. */
    rvx_top = &page;
    assert(on_stack(ALARM) && !asked_stack);
    assert(!on_stack(RES_About_Screen) && asked_stack == RES_About_Screen);
    page.leaving = 1;
    assert(!on_stack(ALARM) && asked_stack == ALARM);
    page.leaving = 0;
    page.page = &page_apple_question;
    assert(!on_stack(ALARM));
    open_alarm(); /* a second time: Apple's method is kept */
    assert(on_stack(ALARM) && !on_stack(RES_About_Screen));
}

/* Gives the message the text `property`. */
static void name_alarm(u32 property)
{
    u32 bytes;
    const struct list *all = host_resource(NULL, Resource_SORC, 0xa11, &bytes);
    ((u32 *)(uintptr_t)all->block[0].data)[SourceBinding_property / 4] = property;
}

/* The page follows the alarms that ring. */
static void test_others(void)
{
    u32 *count = alarms + AlarmsService_triggered_count / 4;
    const struct context *ctx = &page.ctx;
    *count = 1;
    assert(page_apple_screen(&apple) == &page_apple_alarm);
    open_alarm();
    char kept[8];
    snprintf(kept, sizeof kept, "%s", page_apple_alarm.dialog.message_text(ctx));

    /* A load of the calendars frees the title: a draw does not read it. */
    name_alarm(47);
    starts = 0;
    assert(on_stack(ALARM) && !starts);
    assert(!strcmp(page_apple_alarm.dialog.message_text(ctx), kept));

    /* The screen opens before the alarm is among those that ring. */
    *count = 0;
    assert(page_apple_screen(&apple) == &page_apple_alarm);
    open_alarm();
    name_alarm(40);
    *count = 1;
    assert(!strcmp(page_apple_alarm.dialog.message_text(ctx), "m40"));
    *count = 0;
    assert(page_apple_screen(&apple) == &page_apple_alarm);
    open_alarm();
    name_alarm(47);
    *count = 1;
    starts = 0;
    timer.fired(&timer);
    assert(starts == 1 && !strcmp(page_apple_alarm.dialog.message_text(ctx), "m47"));
    name_alarm(40);
    assert(page_apple_screen(&apple) == &page_apple_alarm);
    name_alarm(47);
    starts = 0;

    /* A second one: the look of the selection model brings its text. */
    *count = 2;
    assert(on_stack(ALARM) && starts == 1);
    assert(!strcmp(page_apple_alarm.dialog.message_text(ctx), "m47"));

    /* One that rang since then is shown before a button answers for it. */
    *count = 3;
    *events = 0;
    closes_later = 0;
    u32 closes = closed;
    page.page = &page_apple_alarm;
    assert(!page_apple_alarm.dialog.chosen(ctx, 0));
    taken = "button.menu.up";
    *count = 4;
    struct input in = {.kind = RV_INPUT_KIND_PRESS, .button = RV_BUTTON_MENU};
    assert(page_apple_button(&page, &in));
    in.kind = RV_INPUT_KIND_RELEASE;
    assert(page_apple_button(&page, &in));
    taken = NULL;
    assert(!*events && starts == 3 && closed == closes && !closes_later);

    /* Without an alarm Apple's controller would answer for the first of none. */
    *count = 0;
    assert(!page_apple_alarm.dialog.chosen(ctx, 0));
    assert(!*events && closes_later == 1);
    *count = 1;
    name_alarm(40);
    assert(page_apple_screen(&apple) == &page_apple_alarm);
}

/* The controller reads the highlighted button, with Select and with Menu. */
static void test_answers(void)
{
    closed = 0;
    asks_to_close = 1;
    for (u32 i = 0; i < 2; i++) {
        *events = 0;
        button_read = 9;
        assert(!page_apple_alarm.dialog.chosen(&page.ctx, i));
        assert(button_read == i && closed == 2 * i + 1);
        assert(!strncmp(events, "select(", 7));

        *events = 0;
        button_read = 9;
        taken = "button.menu.up";
        struct input in = {.kind = RV_INPUT_KIND_PRESS, .button = RV_BUTTON_MENU};
        assert(page_apple_button(&page, &in) && !*events);
        in.kind = RV_INPUT_KIND_RELEASE;
        assert(page_apple_button(&page, &in));
        assert(button_read == i && closed == 2 * i + 2);
        taken = NULL;
    }
    asks_to_close = 0;

    /* The highlight stays while another screen is above. */
    page.selected = 1;
    opens = 0;
    page_apple_covered(&page);
    starts = 0;
    page_apple_uncovered(&page);
    assert(page.selected == 1 && starts == 1);
    opens = 1;
}

static void draw_buttons(u32 count)
{
    rvx_drawing = &page;
    for (u32 i = 0; i < count; i++)
        page_question_button(&page, i);
    rvx_drawing = NULL;
}

/* An interface that does not draw the page loses it. */
static void test_undrawn(void)
{
    closes_later = glyphs_built = 0;
    open_alarm();
    draw_buttons(2); /* before the texts of the alarm were there */
    timer.fired(&timer);
    assert(glyphs_built == 1);
    draw_buttons(2);
    starts = 0;
    timer.fired(&timer);
    assert(!starts && !closes_later);

    open_alarm();
    page_question_button(&page, 0); /* read outside a draw */
    page_question_button(&page, 1);
    timer.fired(&timer);
    page.covered = 1;
    starts = 0;
    for (u32 i = 0; i < 9; i++)
        timer.fired(&timer);
    assert(!starts && !closes_later); /* `uncovered` starts the looks again */
    page.covered = 0;
    lcd_off = 1;
    for (u32 i = 0; i < 9; i++)
        timer.fired(&timer);
    assert(starts == 9 && !closes_later);
    lcd_off = 0;
    draw_buttons(1); /* Snooze is missing */
    for (u32 i = 0; i < 3 && !closes_later; i++)
        timer.fired(&timer);
    assert(closes_later == 1);
    assert(!page_apple_screen(&apple)); /* the next one is Apple's */
}

int main(void)
{
    set_up();
    alarm_resources();
    test_opens();
    test_page();
    test_others();
    test_answers();
    test_undrawn();
    puts("alarm page passed");
    return 0;
}
