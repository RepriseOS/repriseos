/* SPDX-License-Identifier: GPL-3.0-only */

/* Brightness and Volume Limit as slider pages. Their controllers give the title and run
 * the event that leaves the screen. They stay inactive: App_BeginVolumeLimitEdit keeps
 * the views it finds. */

#include "apple.h"

enum { BRIGHTNESS_MAX = 100 };

static const uint8_t *volume(void)
{
    return NATIVE_CALL(Volume_Get)();
}

static u32 ceiling(void)
{
    return RV_METHOD(volume(), Volume_ceiling_method, u32 (*)(const void *))(volume());
}

static uint8_t *app(void)
{
    return *(uint8_t **)ADDR_App;
}

static int limits(const struct frame *f)
{
    return f->page == &page_apple_limit;
}

static u32 limit_now(void)
{
    return NATIVE_CALL(Volume_GetLimit)((void *)volume());
}

u32 page_slider_count(const struct frame *f)
{
    return (limits(f) ? ceiling() : BRIGHTNESS_MAX) + 1;
}

u32 page_slider_position(const struct frame *f)
{
    u32 now = limits(f) ? limit_now()
                        : NATIVE_CALL(PreferencesService_GetBrightness)(
                              NATIVE_CALL(PreferencesService_Get)());
    u32 last = page_slider_count(f) - 1;
    return now < last ? now : last;
}

static uint8_t kept; /* Select or Play kept the limit */
static u32 before,
    applied; /* the limit Menu gives back, the volume this page set last */

/* The volume of the user, which a low limit hides. Apple's events apply it too. A volume
 * this page did not set is a new one: Now Playing opens over the page after 10 s. */
static u32 wanted_volume(void)
{
    u32 *wanted = &RV_FIELD(app(), App_volume_limit_saved_volume, u32);
    u32 heard = RV_FIELD(volume(), Volume_current, u32);
    if (heard != applied)
        *wanted = applied = heard;
    return *wanted;
}

/* Whether the limit changed. Volume_SetLimit raises one below a tenth of the ceiling. */
static int set_limit(u32 limit)
{
    u32 old = limit_now(), wanted = wanted_volume();
    NATIVE_CALL(App_SetVolumeLimit)(app(), limit);
    limit = limit_now();
    if (limit == old)
        return 0;
    NATIVE_CALL(App_ApplyVolume)(app(), wanted < limit ? wanted : limit);
    applied = RV_FIELD(volume(), Volume_current, u32);
    NATIVE_CALL(SettingsModel_NotifyVolumeLimit)(
        NATIVE_CALL(SettingsModel_GetInstance)());
    return 1;
}

int page_slider_move(const struct frame *f, int steps)
{
    int now = (int)page_slider_position(f), last = (int)page_slider_count(f) - 1;
    int next = now + steps;
    next = next < 0 ? 0 : next > last ? last : next;
    if (next == now)
        return 0;
    if (limits(f)) {
        kept = 0;
        return set_limit((u32)next);
    }
    NATIVE_CALL(PreferencesService_SetBrightness)(NATIVE_CALL(PreferencesService_Get)(),
                                                  (u32)next);
    NATIVE_CALL(SettingsModel_NotifyBrightness)(
        NATIVE_CALL(SettingsModel_GetInstance)());
    return 1;
}

/* The percent sign as Apple's pane of Brightness shows it. The end of Volume Limit is
 * Off. */
const char *page_slider_label(const struct frame *f, u32 position)
{
    static char text[5];
    u32 last = page_slider_count(f) - 1;
    if (limits(f) && position >= last)
        return rvx_text(NULL, CORE_TEXT(off));
    u32 percent = last ? position * 100 / last : 0;
    char *at = text + sizeof text - 1;
    *--at = '%';
    do
        *--at = (char)('0' + percent % 10);
    while ((percent /= 10) && at > text);
    return at;
}

/* Volume Limit. Select keeps the limit and Menu gives back the one before. A new
 * combination stores the limit of these fields once more (VolumeLimitLockScreen). */

static void begin(void)
{
    u32 limit = before = limit_now();
    RV_FIELD(app(), App_volume_limit_saved, u32) = limit;
    RV_FIELD(app(), App_volume_limit_edit, u32) = limit;
}

static void limit_opened(const struct context *ctx)
{
    (void)ctx;
    kept = 0;
    applied = RV_FIELD(volume(), Volume_current, u32);
    RV_FIELD(app(), App_volume_limit_saved_volume, u32) = applied;
    RV_FIELD(app(), App_volume_limit_ceiling, u32) = ceiling();
    RV_FIELD(app(), App_volume_limit_cancelled, uint8_t) = 0;
    begin();
}

static void keep(void)
{
    kept = 1;
    begin();
    wanted_volume();
}

static void limit_closed(const struct context *ctx)
{
    (void)ctx;
    if (kept)
        return;
    set_limit(before);
    /* The combination opened a locked limit for this visit alone. */
    uint8_t *lock = NATIVE_CALL(ScreenLockService_Get)();
    if (lock && RV_FIELD(lock, ScreenLockService_relock, uint8_t) == 1)
        NATIVE_CALL(ScreenLockService_SetLockState)(lock, ScreenLockState_Locked);
}

static int run_named(struct frame *f, void *name)
{
    return page_run_event(f->stock_controller, name, 1) == RV_OK;
}

/* Below a locked limit's screen is the one that asked for the combination. */
static void leave(struct frame *f)
{
    void *controller = f->ctx.controller;
    apple_answer(f, run_named,
                 ((int (*)(void))ADDR_Platform_UsesVolumeWarningPolicy)()
                     ? "controller.DoneEU"
                     : "controller.Done");
    if (rvx_frame_of(controller) == f)
        rvx_pop_frame(f);
}

void page_slider_select(struct frame *f)
{
    if (!limits(f)) {
        rvx_pop_frame(f);
        return;
    }
    keep();
    leave(f);
}

int page_slider_button(struct frame *f, const struct input *in)
{
    int menu = in->button == RV_BUTTON_MENU, play = in->button == RV_BUTTON_PLAY;
    if (!limits(f) || (!menu && !play) || in->kind == RV_INPUT_KIND_LONG_PRESS)
        return 0;
    if (in->kind != RV_INPUT_KIND_RELEASE)
        return 1;
    if (menu) {
        leave(f);
    } else if (page_slider_position(f) + 1 >= page_slider_count(f)) {
        page_slider_select(f); /* no limit to lock */
    } else {
        void *controller = f->ctx.controller;
        keep();
        apple_answer(f, run_named, "controller.GotoScreen_VolumeLimitLock_Unlocked");
        if (rvx_top_controller() == controller)
            kept = 0; /* the combination did not open */
    }
    return 1;
}

const struct screen page_apple_brightness = {
    .id = "brightness",
    .title_text = apple_title,
    .kind = RV_SCREEN_KIND_SLIDER,
};

const struct screen page_apple_limit = {
    .id = "volume-limit",
    .title_text = apple_title,
    .kind = RV_SCREEN_KIND_SLIDER,
    .opened = limit_opened,
    .closed = limit_closed,
};
