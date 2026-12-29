/* SPDX-License-Identifier: GPL-3.0-only */
#include "runtime/host.h"
#include "runtime/internal.h"
#include "runtime/services/ui_timer.h"

const struct rvx_host rvx_exports __attribute__((used, section(".rvx.exports"))) = {
    .boot = rvx_boot,
    .register_ui = rvx_register_ui,
    .flush = rvx_flush,
    .refresh_startup = rvx_refresh_startup,
    .library_steps = rvx_library_steps,
    .reset = rvx_reset,
    .row = rvx_append_menu_row,
    .events = rvx_menu_events,
    .video = rvx_video_menu,
    .indexed_property = rvx_indexed_property,
    .property = rvx_property,
    .visible = rvx_visible_rows,
    .visibility = rvx_visible_property,
    .toggle = rvx_toggle_row,
    .leave_chain = rvx_leave_chain,
    .capability_magic = "RepriseRVX1",
    .api = RVX_API,
    .firmware_id = RVX_FIRMWARE_ID,
    .stock_view = rvx_stock_view,
    .visible_locate = rvx_visible_locate,
    .crash_owner = rvx_crash_owner,
    .sleep = rvx_ui_timers_sleep,
    .wake = rvx_ui_timers_wake,
};
