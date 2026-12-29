/* SPDX-License-Identifier: GPL-3.0-only */

/* One lock around the glyph work of Apple's fonts.
 *
 * A font collects the characters it should draw in its wanted set.
 * Font_build_glyphs_method walks that set, renders the glyphs through the
 * font's FreeType face and deletes the set. MultiAppDataLoader_Run loads
 * Contacts, Calendar and Notes on a task of its own after boot, and
 * SingleAppDataLoader_Run loads Notes again later. Each load builds every
 * font. The UI task builds the same fonts for Apple's preload, for the
 * runtime's texts and for extensions. A build on one task deletes the set a
 * build on the other still walks, which then reads freed memory or a NULL set.
 *
 * The lock covers every build, and Layout_PreloadGlyphs, which adds a
 * screen's characters on either task. Font_glyph_set_method waits for a build
 * in progress, so it never returns the set that build deletes. The lock is
 * recursive, since a build may add to a fallback font's set. A waiting UI task
 * lends its priority to the loader.
 *
 * The UI task adds characters and then builds without holding the lock in
 * between, and must not block there. A loader therefore runs below the UI
 * task: SingleAppDataLoader_Run starts above it and drops here. The characters
 * of a canvas wait longer (glyphs.c). A loader's build in between builds them.
 *
 * A normal build first frees every strike of a font that has ten or more. The
 * preload has asked for all characters by then. A loader asks only for those of
 * its own screens, so its builds append and free nothing. */

#include "runtime/internal.h"
#include "runtime/hooks/core_sites.h"
#include "osos.h"
#include "rv_api.h"
#include "osos-2.0.5.h"

static u32 lock[Lock_bytes / 4];
static u32 ui_task, ui_priority;

u32 rvx_strikes_freed;

/* Lets the UI task finish what it adds before another task builds. */
static void run_below_ui(void)
{
    if (NATIVE_CALL(Kernel_GetCurrentTask_thunk)() != ui_task &&
        NATIVE_CALL(Kernel_GetPriority_thunk)(0) <= ui_priority)
        NATIVE_CALL(Kernel_SetPriority_thunk)(0, ui_priority + 1);
}

static u32 locked(const void *next, u32 a, u32 b, u32 c)
{
    NATIVE_CALL(Lock_Acquire)(lock);
    u32 result = rvx_next(next, a, b, c, 0, 0, 0);
    NATIVE_CALL(Lock_Release)(lock);
    return result;
}

static u32 build_glyphs(u32 font, u32 kind, u32 count, const void *next)
{
    if (kind == GlyphStrikeKind_Normal &&
        NATIVE_CALL(Kernel_GetCurrentTask_thunk)() != ui_task)
        kind = GlyphStrikeKind_Append;
    /* A transient build frees the last one, the title of the song before. */
    if (kind == GlyphStrikeKind_Normal || kind == GlyphStrikeKind_Transient)
        rvx_strikes_freed++;
    run_below_ui();
    return locked(next, font, kind, count);
}

static u32 preload_layout(u32 layout, u32 screen, const void *next)
{
    run_below_ui();
    rvx_boot_progress_layout();
    return locked(next, layout, screen, 0);
}

static u32 glyph_set(u32 font, const void *next)
{
    return locked(next, font, 0, 0);
}

RVX_BOOT_DATA static const struct rvx_hook hooks[] = {
    {RV_CORE_SITE_ScalableFont_BuildGlyphs_slot, (u32)build_glyphs, 0,
     RV_HOOK_MODE_FILTER, 0},
    {RV_CORE_SITE_SbitFont_BuildGlyphs_slot, (u32)build_glyphs, 0, RV_HOOK_MODE_FILTER,
     0},
    {RV_CORE_SITE_ScalableFont_GetGlyphSet_slot, (u32)glyph_set, 0, RV_HOOK_MODE_FILTER,
     0},
    {RV_CORE_SITE_SbitFont_GetGlyphSet_slot, (u32)glyph_set, 0, RV_HOOK_MODE_FILTER, 0},
    {RV_CORE_SITE_Layout_PreloadGlyphs_entry, (u32)preload_layout, 0,
     RV_HOOK_MODE_FILTER, 0},
};

/* UI task, before the loaders start. */
RVX_BOOT void rvx_font_lock_bind(void)
{
    ui_task = NATIVE_CALL(Kernel_GetCurrentTask_thunk)();
    ui_priority = NATIVE_CALL(Kernel_GetPriority_thunk)(0);
    NATIVE_CALL(Lock_Init)(lock);
    for (u32 i = 0; i < sizeof hooks / sizeof *hooks; i++)
        rvx_bind_core(hooks + i);
}
