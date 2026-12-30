/* SPDX-License-Identifier: GPL-3.0-only */
#include "runtime/internal.h"
#include "osos.h"
#include "rv_debug.h"

/* The record's `file` is the package id, which a package's file name
 * matches for every first-party extension. Rejected packages are on their
 * own list and absent here. */
static struct rv_debug_info debug = {
    REPRISE_BUILD_ID,
    &rvx_packages,
    offsetof(struct rvx_package, next),
    offsetof(struct rvx_package, owner),
    offsetof(struct rvx_package, id),
    offsetof(struct rvx_package, live),
    offsetof(struct rvx_package, peak),
    offsetof(struct rvx_package, failure),
    0,
};

/* MainHeap is set while Apple boots, after this record is linked. */
const struct rv_debug_info *rv_debug_info(void)
{
    debug.heap = *(void **)ADDR_MainHeap;
    return &debug;
}

/* RepriseOS turns extensions on and off only at boot. */
int rv_debug_set_enabled(const char *file, int enabled)
{
    (void)file;
    (void)enabled;
    return RV_UNSUPPORTED;
}

int rv_debug_site_argc(uint32_t site)
{
    return rvx_site_argc(site);
}

void (*volatile rvx_trace_probe)(u32 kind, u32 argument);

rv_trace_probe volatile *rv_debug_trace_slot(void)
{
    return &rvx_trace_probe;
}

rv_game_probe volatile *rv_debug_game_slot(void)
{
    static rv_game_probe volatile probe;
    return &probe;
}
