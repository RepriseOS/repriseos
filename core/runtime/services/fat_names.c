/* SPDX-License-Identifier: GPL-3.0-only */
#include "runtime/internal.h"
#include "runtime/hooks/core_sites.h"
#include "rv_api.h"

/* A FAT long name whose records cross a directory sector. OSOS starts the
 * second sector's part 13 bytes per slot into the name. The first sector holds
 * 13 UTF-16 units per slot and ends its UTF-8 text with a zero, so a name with
 * characters of more than one byte is cut or overwritten. Advance over the
 * extra bytes and keep the converter's four-byte reserve. */
static u32 continue_name(char *dst, u32 capacity, u32 entries, u32 slots, const void *next)
{
    if (capacity > 256 || slots > 16)
        return (uintptr_t)dst;
    while (capacity && *dst) {
        dst++;
        capacity--;
    }
    if (capacity <= 4)
        return (uintptr_t)dst;
    return rvx_next(next, (uintptr_t)dst, capacity, entries, slots, 0, 0);
}

/* After the extensions start: Folder Sync up to 0.1.11 patches the same call
 * with the same fix, and the bind then fails on the changed word. */
RVX_BOOT void rvx_fat_names_bind(void)
{
    RVX_BOOT_DATA static const struct rvx_hook hook = {RV_CORE_SITE_Fat_LongNameContinue_call,
                                         (u32)continue_name, 0, RV_HOOK_MODE_FILTER, 0};
    rvx_bind_core(&hook);
}
