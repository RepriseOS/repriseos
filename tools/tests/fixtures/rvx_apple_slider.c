/* SPDX-License-Identifier: GPL-3.0-only */
/* Brightness and Volume Limit as slider pages: their range, what Select keeps and Menu
 * gives back, and the lock of the limit. */
#include <assert.h>
#include <string.h>
#pragma GCC diagnostic ignored "-Wpragmas"
#pragma GCC diagnostic ignored "-Wunknown-warning-option"
#pragma GCC diagnostic ignored "-Wint-to-pointer-cast"
#pragma GCC diagnostic ignored "-Wint-to-void-pointer-cast"
#pragma GCC diagnostic ignored "-Wpointer-to-int-cast"
#pragma GCC diagnostic ignored "-Wvoid-pointer-to-int-cast"
#define _Static_assert(...)
#include "../../../core/apple/osos.h"
#include "../../../core/resident/patch.h"
#undef PATCH_ARM
#define PATCH_ARM
#include "../../../core/runtime/internal.h"
#include "../../../core/runtime/ui/screens.h"
#include "../../../core/runtime/libraries/pages/apple.h"
#undef _Static_assert

enum { CEILING = 200 };

static uint8_t app_block[App_volume_limit_cancelled + 1], *app_pointer = app_block;
static uint8_t lock_block[ScreenLockService_relock + 1];
static uint8_t volume_block[Volume_current + 4];
#define HEARD RV_FIELD(volume_block, Volume_current, u32)
static u32 limit, shine, notes, lock_state;
static int warns;

static u32 host_ceiling(const void *v)
{
    assert(v == volume_block);
    return CEILING;
}

static void *host_Volume_Get(void)
{
    return volume_block;
}

static u32 host_Volume_GetLimit(void *v)
{
    (void)v;
    return limit;
}

static void host_App_SetVolumeLimit(void *a, u32 v)
{
    assert(a == app_block);
    limit = v < CEILING / 10 ? CEILING / 10 : v; /* Volume_SetLimit */
}

static void host_App_ApplyVolume(void *a, u32 v)
{
    assert(a == app_block);
    HEARD = v < limit ? v : limit;
}

static void *host_PreferencesService_Get(void)
{
    return app_block;
}

static u32 host_PreferencesService_GetBrightness(void *s)
{
    (void)s;
    return shine;
}

static void host_PreferencesService_SetBrightness(void *s, u32 v)
{
    (void)s;
    shine = v;
}

static void *host_SettingsModel_GetInstance(void)
{
    return app_block;
}

static void host_SettingsModel_NotifyBrightness(void *m)
{
    (void)m;
    notes++;
}

static void host_SettingsModel_NotifyVolumeLimit(void *m)
{
    (void)m;
    notes++;
}

static void *host_ScreenLockService_Get(void)
{
    return lock_block;
}

static int host_ScreenLockService_SetLockState(void *s, int state)
{
    assert(s == lock_block);
    lock_state = (u32)state;
    return 1;
}

static int policy(void)
{
    return warns;
}

#undef ADDR_App
#define ADDR_App (&app_pointer)
#undef ADDR_Platform_UsesVolumeWarningPolicy
#define ADDR_Platform_UsesVolumeWarningPolicy policy
#undef NATIVE_CALL
#define NATIVE_CALL(name) host_##name
#undef RV_METHOD
#define RV_METHOD(object, offset, type) (host_ceiling)
/* The build numbers the texts. */
#undef CORE_TEXT
#define CORE_TEXT(name) 1
#include "../../../core/runtime/libraries/pages/slider.c"

static struct frame page;
static int pops, closes_itself, handled, combination;
static char event[64];

const char *apple_title(const struct context *ctx)
{
    (void)ctx;
    return "title";
}

const char *rvx_text(const Pkg *p, uint16_t id)
{
    (void)p, (void)id;
    return "Off";
}

/* The combination opens over the page. */
void *rvx_top_controller(void)
{
    return combination ? app_block : page.ctx.controller;
}

void rvx_pop_frame(struct frame *f)
{
    assert(f == &page);
    pops++;
}

struct frame *rvx_frame_of(void *c)
{
    return c == page.ctx.controller && !closes_itself ? &page : NULL;
}

int page_run_event(void *controller, const char *name, int stand_in)
{
    assert(controller == app_block && stand_in);
    strcpy(event, name);
    return RV_OK;
}

int apple_answer(struct frame *f, int (*events)(struct frame *, void *), void *argument)
{
    handled++;
    return events(f, argument);
}

static void open(const struct screen *s, u32 volume)
{
    page = (struct frame){.page = s, .stock_controller = app_block};
    page.ctx.controller = &page;
    HEARD = volume;
    combination = 1;
    *event = 0;
    pops = 0;
    lock_state = 9;
    if (s->opened)
        s->opened(&page.ctx);
}

static int button(unsigned kind, unsigned which)
{
    const struct input in = {.kind = (uint8_t)kind, .button = (uint8_t)which};
    return page_slider_button(&page, &in);
}

static void test_brightness(void)
{
    shine = 50;
    open(&page_apple_brightness, 0);
    assert(page_slider_count(&page) == 101 && page_slider_position(&page) == 50);
    assert(page_slider_move(&page, -60) && !shine && notes == 1);
    assert(!page_slider_move(&page, -1) && notes == 1);
    assert(page_slider_move(&page, 200) && shine == 100);
    assert(!strcmp(page_slider_label(&page, 100), "100%"));
    assert(!strcmp(page_slider_label(&page, 0), "0%"));
    assert(!button(RV_INPUT_KIND_RELEASE, RV_BUTTON_MENU));
    page_slider_select(&page);
    assert(pops == 1 && !*event);
}

static void test_limit(void)
{
    limit = CEILING;
    open(&page_apple_limit, 90);
    assert(page_slider_count(&page) == CEILING + 1);
    assert(!strcmp(page_slider_label(&page, CEILING), "Off"));
    assert(!strcmp(page_slider_label(&page, 100), "50%"));
    /* The volume goes down with the limit and comes back with it. */
    assert(page_slider_move(&page, -50) && limit == 150 && HEARD == 90);
    assert(page_slider_move(&page, -100) && limit == 50 && HEARD == 50);
    assert(page_slider_move(&page, 100) && HEARD == 90);

    /* Menu acts on its release, gives the limit back and pops a page that is left. */
    assert(button(RV_INPUT_KIND_PRESS, RV_BUTTON_MENU) && !*event);
    assert(!button(RV_INPUT_KIND_LONG_PRESS, RV_BUTTON_MENU) && !*event);
    assert(button(RV_INPUT_KIND_RELEASE, RV_BUTTON_MENU));
    assert(!strcmp(event, "controller.Done") && pops == 1);
    page_apple_limit.closed(&page.ctx);
    assert(limit == CEILING && HEARD == 90 && lock_state == 9);

    /* Select keeps it. */
    open(&page_apple_limit, 90);
    page_slider_move(&page, -150);
    warns = closes_itself = 1;
    page_slider_select(&page);
    assert(!strcmp(event, "controller.DoneEU") && !pops);
    page_apple_limit.closed(&page.ctx);
    assert(limit == 50 && lock_state == 9);
    warns = closes_itself = 0;
}

/* The volume changes while the page is open, and the limit ends above 0. */
static void test_volume(void)
{
    limit = CEILING;
    open(&page_apple_limit, 180);
    HEARD = 60;
    page_apple_limit.closed(&page.ctx);
    assert(limit == CEILING && HEARD == 60);

    open(&page_apple_limit, 180);
    page_slider_move(&page, -100);
    assert(limit == 100 && HEARD == 100);
    HEARD = 60;
    page_apple_limit.closed(&page.ctx);
    assert(limit == CEILING && HEARD == 60);

    open(&page_apple_limit, 180);
    page_slider_move(&page, -100);
    HEARD = 60;
    page_slider_select(&page);
    assert(RV_FIELD(app_block, App_volume_limit_saved_volume, u32) == 60);
    page_apple_limit.closed(&page.ctx);
    assert(limit == 100 && HEARD == 60);

    assert(page_slider_move(&page, -99) && limit == 20 && HEARD == 20);
    assert(!page_slider_move(&page, -1) && limit == 20 && HEARD == 20);
}

static void test_lock(void)
{
    /* Play without a limit has nothing to lock. */
    limit = CEILING;
    open(&page_apple_limit, 90);
    assert(button(RV_INPUT_KIND_RELEASE, RV_BUTTON_PLAY));
    assert(!strcmp(event, "controller.Done"));

    open(&page_apple_limit, 90);
    page_slider_move(&page, -60);
    assert(button(RV_INPUT_KIND_RELEASE, RV_BUTTON_PLAY));
    assert(!strcmp(event, "controller.GotoScreen_VolumeLimitLock_Unlocked"));
    assert(RV_FIELD(app_block, App_volume_limit_edit, u32) == 140);
    assert(RV_FIELD(app_block, App_volume_limit_saved, u32) == 140);
    page_apple_limit.closed(&page.ctx);
    assert(limit == 140);

    /* The combination did not open: Menu gives the limit of Play back and locks. */
    lock_block[ScreenLockService_relock] = 1;
    open(&page_apple_limit, 90);
    page_slider_move(&page, -20);
    combination = 0;
    button(RV_INPUT_KIND_RELEASE, RV_BUTTON_PLAY);
    page_slider_move(&page, -20);
    page_apple_limit.closed(&page.ctx);
    assert(limit == 120 && lock_state == ScreenLockState_Locked);

    /* A limit the combination opened locks again, except after Select. */
    lock_block[ScreenLockService_relock] = 1;
    open(&page_apple_limit, 90);
    page_apple_limit.closed(&page.ctx);
    assert(lock_state == ScreenLockState_Locked);
    open(&page_apple_limit, 90);
    page_slider_select(&page);
    page_apple_limit.closed(&page.ctx);
    assert(lock_state == 9);
}

int main(void)
{
    test_brightness();
    test_limit();
    test_volume();
    test_lock();
    assert(handled);
    return 0;
}
