/* SPDX-License-Identifier: GPL-3.0-only */
#include "runtime/host.h"
#include "runtime/internal.h"
#include "runtime/services/ui_timer.h"

const struct rvx_host rvx_exports __attribute__((used, section(".rvx.exports"))) = {
    .boot = cfw_rvx_boot,
    .register_ui = cfw_rvx_register_ui,
    .flush = cfw_rvx_flush,
    .refresh_startup = cfw_rvx_refresh_startup,
    .library_steps = cfw_rvx_library_steps,
    .reset = cfw_rvx_reset,
    .row = cfw_rvx_menu_row,
    .events = cfw_rvx_menu_events,
    .video = cfw_rvx_video_menu,
    .indexed_property = cfw_rvx_indexed_property,
    .property = cfw_rvx_property,
    .visible = cfw_rvx_visible_rows,
    .visibility = cfw_rvx_visible_property,
    .toggle = cfw_rvx_toggle_row,
    .leave_chain = rvx_leave_chain,
    .capability_magic = "RepriseRVX1",
    .api = RVX_API,
    .firmware_id = RVX_FIRMWARE_ID,
    .stock_view = rvx_stock_view,
    .visible_locate = cfw_rvx_visible_locate,
    .crash_owner = rvx_crash_owner,
    .sleep = rvx_ui_timers_sleep,
    .wake = rvx_ui_timers_wake,
};
