/* SPDX-License-Identifier: GPL-3.0-only */

/* Small calls to Apple's firmware that many extensions make: a clock, a wait, the state
 * of disk mode and Apple's pictures. All are inline and work on every core. */

#ifndef RV_SYSTEM_H
#define RV_SYSTEM_H
#include "osos-2.0.5.h"
#include "rv_api.h"

/* Microseconds, for measuring how long something takes. Subtract two values as uint32_t.
 * The count starts again from 0 after about 71 minutes, and when the iPod wakes from a
 * sleep. Any context. */
static inline uint32_t rv_clock_us(void)
{
    return Clock_GetMicroseconds();
}

/* Waits `ms` milliseconds, 1 or more, and lets other tasks run. For the extension's work
 * on a background task: on the UI task the screen and the buttons wait too. Use
 * rv_timer_start there. */
static inline void rv_task_sleep(uint32_t ms)
{
    Scheduler_YieldOrDelay(ms);
}

/* 1 from the moment a computer asks for the disk until the music library has loaded again
 * after it, and during rv_media_library_reload. Do not open files in that time, except in
 * the `run` of an rv_media_library_step. 0 while the iPod starts. Any task. */
static inline int rv_disk_mode_active(void)
{
    return App &&
           RV_FIELD(App, App_disk_mode_state, volatile uint8_t) != DiskModeState_Idle;
}

/* Apple's picture `id`, a RES_*_Image or RES_*_Bitmap of osos-2.0.5.h, for rv_gfx_bitmap.
 * NULL when there is none. It belongs to the firmware: do not free or change it. A theme
 * can replace it, so ask on every draw. UI task. */
static inline const void *rv_stock_bitmap(uint32_t id)
{
    return ResourceService_GetBitmap(UI_GetResourceService(), id);
}

#endif
