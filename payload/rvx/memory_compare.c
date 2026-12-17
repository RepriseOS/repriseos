/* SPDX-License-Identifier: GPL-3.0-only */

/* MediaBrowser_BuildGroupedValues compares each entry's group string with the one
 * before it when the two lengths match. Within a group both name the same cache
 * string, so most of these compares have identical inputs: 1,500,000 of them at boot
 * with 80,000 tracks, 1,234 instructions each in SongText_CompareUtf16 (leading
 * blanks skipped, units folded through the collation table). Identical inputs
 * compare equal by construction, and the function's one side effect, the lazy
 * default of SongText_CompareOptions, is left to the next compare of different
 * strings. Equal lengths and equal units answer 0 here; anything else goes to Apple.
 * The site's own length compare guards the call, so the unit counts are equal on
 * entry; the test stays because the compiler lays the unit loop out one instruction
 * per unit shorter with it. */

#include "internal.h"
#include "memory.h"
#include "../../rvx-sdk/rv_api.h"
#include "../../rvx-sdk/rv_sites.h"
#include "../../rvx-sdk/osos-2.0.5.h"

static uint32_t compare_grouped(uint32_t collation, uint32_t a, uint32_t a_units,
                                uint32_t b, const void *next, uint32_t b_units)
{
    if (a_units == b_units) {
        const uint16_t *x = (const uint16_t *)a;
        const uint16_t *y = (const uint16_t *)b;
        uint32_t i = 0;
        while (i < a_units && x[i] == y[i])
            i++;
        if (i == a_units)
            return 0;
    }
    return rvx_next(next, collation, a, a_units, b, b_units, 0);
}

static const struct rvx_hook compare_hook = {
    RV_SITE_MediaBrowser_BuildGroupedValues_CompareUtf16_call, (u32)compare_grouped, 0,
    RV_HOOK_MODE_FILTER, 0};

void rvx_compare_bind(void)
{
    rvx_bind_core(&compare_hook);
}
