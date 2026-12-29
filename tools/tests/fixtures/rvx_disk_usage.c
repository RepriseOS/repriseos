/* SPDX-License-Identifier: GPL-3.0-only */
/* rv_disk_usage_get: the sizes, what is left for `other`, and when it answers. */
#include <assert.h>
/* The firmware's addresses fit 32 bits, the host's do not. */
#pragma GCC diagnostic ignored "-Wint-to-pointer-cast"
#pragma GCC diagnostic ignored "-Wpointer-to-int-cast"
#define _Static_assert(...)
#include "../../../core/apple/osos.h"
#include "../../../core/resident/patch.h"
#undef PATCH_ARM
#define PATCH_ARM
static void *app_pointer;
#undef ADDR_App
#define ADDR_App (&app_pointer)
#include "../../../core/runtime/internal.h"
#include "../../../core/runtime/libraries/pages/page.h"
#undef _Static_assert
#undef NATIVE_CALL
#define NATIVE_CALL(name) fake_##name

static uint64_t app[App_disk_mode_state / 8 + App_browser / 8 + 2],
    browser[MediaBrowser_preferences / 8 + 2];

static uint64_t total = 1000, free_bytes = 100, audio = 300, video = 200, photos = 50;
static int ready = 1;

static uint64_t fake_Disk_GetTotalBytes(void)
{
    return total;
}

static uint64_t fake_Disk_GetCachedFreeBytes(void)
{
    return free_bytes;
}

static uint64_t fake_Library_GetAudioBytes(void *b)
{
    return b == browser ? audio : 0;
}

static uint64_t fake_Library_GetVideoBytes(void *b)
{
    return b == browser ? video : 0;
}

static uint64_t fake_Library_GetPhotoBytes(void *b)
{
    return b == browser ? photos : 0;
}

int rvx_ready(void)
{
    return ready;
}

#include "../../../core/runtime/libraries/pages/usage.c"

int main(void)
{
    struct rv_disk_usage u = {.size = sizeof u};
    app_pointer = app;
    RV_FIELD(app, App_disk_mode_state, uint8_t) = DiskModeState_Idle;
    assert(rv_disk_usage_get(&u) == RV_NOT_READY); /* no library yet */
    RV_FIELD(app, App_browser, void *) = browser;
    assert(rv_disk_usage_get(&u) == RV_NOT_READY && !u.total);
    RV_FIELD(browser, MediaBrowser_preferences, void *) = browser;
    assert(rv_disk_usage_get(&u) == RV_OK && u.size == sizeof u);
    assert(u.total == 1000 && u.free == 100 && u.audio == 300 && u.video == 200 &&
           u.photos == 50 && u.other == 350);
    audio = 5000; /* a library that is not the disk's */
    assert(rv_disk_usage_get(&u) == RV_OK && !u.other);

    u.size--;
    assert(rv_disk_usage_get(&u) == RV_BAD_ARGUMENT);
    assert(rv_disk_usage_get(NULL) == RV_BAD_ARGUMENT);
    u.size++;
    RV_FIELD(app, App_disk_mode_state, uint8_t) = DiskModeState_Idle + 1;
    assert(rv_disk_usage_get(&u) == RV_NOT_READY);
    RV_FIELD(app, App_disk_mode_state, uint8_t) = DiskModeState_Idle;
    ready = 0;
    assert(rv_disk_usage_get(&u) == RV_NOT_READY);
    return 0;
}
