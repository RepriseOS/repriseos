/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once

/* The screen is dark once the backlight was off for RVX_DARK_MS, unless the
 * Backlight setting is Always Off. Extension timers and the events `position`
 * and `minute` wait then. */
enum { RVX_DARK_MS = 10000 };

/* Follows the backlight from now on. Until the first call nothing counts as
 * dark. UI task. */
void rvx_dark_watch(void);
/* UI task. */
int rvx_is_dark(void);
/* The backlight's state or its setting changed. Any task that may wait. */
void rvx_backlight_moved(void);

/* What follows the state, on the UI task: timers.c and library.c. */
void rvx_timers_dark(int dark);
void rvx_events_dark(int dark);
