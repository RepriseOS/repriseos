/* SPDX-License-Identifier: GPL-3.0-only */
/* Where a screen may open: not over a lock screen, and with care over a game or a
 * video. */

#include "screens.h"

int rvx_combination_needed(void)
{
    return RV_FIELD((void *)ADDR_DebugOptions, DebugOptions_locked, uint8_t);
}

/* A screen over a lock screen is a way around the lock. So is one over Apple's Main menu
 * before it opens the lock screen, and one over the charging screen or an alarm above the
 * lock screen. */
int rvx_locked(void)
{
    void *top = rvx_top_controller();
    switch (top ? rvx_screen_id(top) : 0) {
    case RES_Lock_Screen:
    case RES_LockConfirmation_Screen:
    case RES_LockediPod_Screen:
    case RES_VolumeLimitLock_Screen:
        return 1;
    default:
        return rvx_combination_needed();
    }
}

int rv_ui_popup_should_wait(void)
{
    void *top = rvx_top_controller();
    switch (top ? rvx_screen_id(top) : 0) {
    case RES_Game_Screen:
    case RES_NowPlaying_Screen_TVOutAsk:
    case RES_NowPlaying_Screen_TVOut_ConnectCable:
    case RES_NowPlaying_Screen_Video_TVOut:
        return 1;
    case RES_NowPlaying_Screen:
        return RV_FIELD(top, MusicNowPlayingScreenController_item_is_video, uint8_t) ||
               rvx_locked();
    default:
        return rvx_locked();
    }
}
