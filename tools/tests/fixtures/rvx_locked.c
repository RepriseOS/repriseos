/* SPDX-License-Identifier: GPL-3.0-only */
/* Where a screen may open: rvx_locked and rv_ui_popup_should_wait. */
#include <assert.h>
#pragma GCC diagnostic ignored "-Wint-to-pointer-cast"
#pragma GCC diagnostic ignored "-Wpointer-to-int-cast"
#define _Static_assert(...)
#include "../../../core/apple/osos.h"
#include "../../../core/resident/patch.h"
#undef PATCH_ARM
#define PATCH_ARM
#include "../../../core/runtime/internal.h"
#undef _Static_assert

static uint8_t options[DebugOptions_locked + 1],
    controller[MusicNowPlayingScreenController_item_is_video + 1];
static u32 screen; /* on top, 0 for none */
#undef ADDR_DebugOptions
#define ADDR_DebugOptions options

void *rvx_top_controller(void)
{
    return screen ? controller : NULL;
}

u32 rvx_screen_id(void *c)
{
    assert(c == controller);
    return screen;
}

#include "../../../core/runtime/ui/locked.c"

static int locked_on(u32 id)
{
    screen = id;
    return rvx_locked();
}

int main(void)
{
    static const u32 locks[] = {RES_Lock_Screen, RES_LockConfirmation_Screen,
                                RES_LockediPod_Screen, RES_VolumeLimitLock_Screen};
    static const u32 others[] = {0, RES_MainMenus_Main_Screen, RES_ChargingMode_Screen,
                                 RES_NowPlaying_Screen};
    for (unsigned i = 0; i < 4; i++) {
        assert(locked_on(locks[i]) && rv_ui_popup_should_wait());
        assert(!locked_on(others[i]) && !rv_ui_popup_should_wait());
    }
    /* Setting a combination locks nothing yet, and a locked iPod shows other screens. */
    assert(!rvx_combination_needed());
    options[DebugOptions_locked] = 1;
    assert(rvx_combination_needed());
    for (unsigned i = 0; i < 4; i++)
        assert(locked_on(locks[i]) && locked_on(others[i]) && rv_ui_popup_should_wait());
    options[DebugOptions_locked] = 0;

    screen = RES_Game_Screen;
    assert(!rvx_locked() && rv_ui_popup_should_wait());
    screen = RES_NowPlaying_Screen;
    controller[MusicNowPlayingScreenController_item_is_video] = 1;
    assert(!rvx_locked() && rv_ui_popup_should_wait());
    return 0;
}
