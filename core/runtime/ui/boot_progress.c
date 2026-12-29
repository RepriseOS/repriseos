/* SPDX-License-Identifier: GPL-3.0-only */

/* The progress bar under Apple's logo while RepriseOS starts.
 *
 * The NOR loader leaves the logo in the panel's own memory. OSOS writes
 * nothing to the panel before the first frame of its UI, so the bar goes
 * straight to the panel, the way LcdPanel_WritePixels does. It uses the pieces
 * of Disk Mode's progress bar from Apple's resources. The panel is not read
 * back: the pieces blend onto the colours the logo picture has at the bar.
 *
 * The UI task does all of the work before its message loop runs, so no timer
 * fires. The bar moves when that work passes one of the calls below or reads the
 * disk. */

#include "runtime/internal.h"
#include "runtime/hooks/core_sites.h"
#include "runtime/ui/screen.h"
#include "osos.h"
#include "osos-2.0.5.h"
#include "rv_api.h"
#include "resident/patch.h"

#define REG32(address) (*(volatile u32 *)(address))

enum { PANEL_WIDTH = 320, PANEL_HEIGHT = 240 };

/* Even, as LcdPanel_WritePixels wants its width. */
enum { BAR_X = 80, BAR_Y = 182, BAR_WIDTH = 160, BAR_HEIGHT = 12 };

/* The narrowest fill is its two caps. The extensions get half a pixel each, up to
 * this many pixels. */
enum { START = 14, MOST_EXTENSIONS = 20 };

/* The parts of the boot after the extensions load, in order. LISTS is what the
 * library builds after the import, SETUP the work up to the first view template. */
enum { ARTWORK, IMPORT, LISTS, SETUP, TEMPLATES, SCREENS, FONTS, PARTS };

/* The milliseconds a part takes, and those each MiB of its file adds: the artwork
 * database for ARTWORK, the iTunesDB for the others. Measured on an iPod with a
 * library of 73 MiB. */
RVX_BOOT_DATA static const struct {
    uint16_t ms, ms_per_mib;
} costs[PARTS] = {
    [ARTWORK] = {200, 210}, [IMPORT] = {500, 390},   [LISTS] = {200, 215},
    [SETUP] = {4000, 75},   [TEMPLATES] = {3300, 0}, [SCREENS] = {3300, 0},
    [FONTS] = {5400, 0},
};

/* Calls in one boot: UI_CreateTemplateFromResource, once per View resource,
 * and Layout_PreloadGlyphs, once per layout. */
enum { TEMPLATE_CALLS = 149, LAYOUT_CALLS = 340 };

enum { EMPTY_LEFT, EMPTY_FILL, EMPTY_RIGHT, FULL_LEFT, FULL_FILL, FULL_RIGHT, PIECES };

RVX_BOOT_DATA static const u32 piece_ids[PIECES] = {
    RES_DiskModeImage_Progress_Empty_LeftCap,  RES_DiskModeImage_Progress_Empty_Fill,
    RES_DiskModeImage_Progress_Empty_RightCap, RES_DiskModeImage_Progress_Full_LeftCap,
    RES_DiskModeImage_Progress_Full_Fill,      RES_DiskModeImage_Progress_Full_RightCap,
};

/* What stays in memory. The rest of this file is start-up code, which
 * rvx_boot_end frees. The UI task and the disk task move the bar under the lock. */
static u32 lock[Lock_bytes / 4];
static void (*volatile on_disk)(void), (*volatile on_layout)(void);
static void (*volatile on_end)(void);

static void call(void (*volatile *handler)(void))
{
    if (!*handler)
        return;
    NATIVE_CALL(Lock_Acquire)(lock);
    if (*handler)
        (*handler)();
    NATIVE_CALL(Lock_Release)(lock);
}

void rvx_boot_progress_disk(void)
{
    call(&on_disk);
}

void rvx_boot_progress_layout(void)
{
    call(&on_layout);
}

void rvx_boot_progress_end(void)
{
    call(&on_end);
}

RVX_BOOT_STATE static struct {
    const uint8_t *pieces[PIECES]; /* BMaps in Apple's image */
    u32 task;
    u32 entered_us;            /* when the current part began */
    u32 ms[PARTS];             /* what each part should take */
    uint8_t first, end[PARTS]; /* where the parts begin and each ends, in pixels */
    uint16_t fill, templates, layouts;
    uint16_t from; /* the first column of the current write */
    uint8_t running, drawn, planned, part, waiting_for_font;
} bar;

RVX_BOOT static u32 piece_width(u32 piece)
{
    const int32_t *bounds = (const int32_t *)(bar.pieces[piece] + BMap_bounds);
    return (u32)(bounds[3] - bounds[1]);
}

/* The pixel of `piece` at (x, y), as 0xAARRGGBB. */
RVX_BOOT static u32 piece_pixel(u32 piece, u32 x, u32 y)
{
    const uint8_t *b = bar.pieces[piece];
    u32 stride = *(const uint16_t *)(b + BMap_stride);
    if (*(const uint16_t *)(b + BMap_format) != BMapFormat_Indexed8)
        return *(const u32 *)(b + BMap_payload + y * stride + x * 4);
    const u32 *palette = (const u32 *)(b + BMap_palette);
    u32 colors = *(const u32 *)(b + BMap_colors);
    u32 index = ((const uint8_t *)(palette + colors))[y * stride + x];
    return index < colors ? palette[index] : 0;
}

/* The pixel of a bar of `width` with the caps `left` and `left` + 2. */
RVX_BOOT static u32 strip_pixel(u32 left, u32 width, u32 x, u32 y)
{
    u32 right = width - piece_width(left + 2);
    if (x < piece_width(left))
        return piece_pixel(left, x, y);
    return x < right ? piece_pixel(left + 1, 0, y)
                     : piece_pixel(left + 2, x - right, y);
}

/* `above`, 0xAARRGGBB, on `below`. */
RVX_BOOT u32 rvx_boot_blend(u32 below, u32 above)
{
    u32 alpha = above >> 24, out = 0;
    for (u32 shift = 0; shift < 24; shift += 8) {
        u32 a = above >> shift & 255, b = below >> shift & 255;
        out |= (a * alpha + b * (255 - alpha) + 127) / 255 << shift;
    }
    return out;
}

/* The logo picture darkens evenly from the bar's first row to its last. */
RVX_BOOT static u32 backdrop(u32 y)
{
    return (83 - y / 3) << 16 | (93 - y / 2) << 8 | (102 - y * 5 / 12);
}

RVX_BOOT static u32 bar_pixel(u32 x, u32 y)
{
    x += bar.from;
    u32 color = rvx_boot_blend(backdrop(y), strip_pixel(EMPTY_LEFT, BAR_WIDTH, x, y));
    if (x < bar.fill)
        color = rvx_boot_blend(color, strip_pixel(FULL_LEFT, bar.fill, x, y));
    return color;
}

/* Writes `width` x `height` pixels to the panel at (x, y), with an even `width`.
 * `pixel` gives the colour of one, counted from there. Returns RVX_PANEL_UI once
 * Apple's display pipe shows a layer: the UI owns the screen from then on.
 * DisplayPipe_Open turns on the pipe's clock and opens the panel's port to it,
 * so the pipe's registers are read only with both on. The port closes for
 * the write and opens again as DisplayPipe_Open leaves it, on the full window. */
RVX_BOOT int rvx_boot_panel_write(u32 x, u32 y, u32 width, u32 height,
                                  u32 (*pixel)(u32, u32))
{
    const u32 *state = (const u32 *)ADDR_LcdPanel_state;
    const uint8_t *panel = (const uint8_t *)state[LcdPanelState_descriptor / 4];
    void *panel_lock = (void *)state[LcdPanelState_lock / 4];
    if (!panel || !panel_lock)
        return RVX_PANEL_OFF;
    NATIVE_CALL(Lock_Acquire)(panel_lock);
    u32 clock = NATIVE_CALL(LCD_ClockAcquire)();
    u32 port = REG32(LCD_BASE + LcdRegs_pipe_open);
    int pipe = port && !(REG32(ClockRegister_PowerGate0) & PowerGate0_DisplayPipe);
    int ours = !pipe || !(REG32(DISPLAY_PIPE_BASE + DisplayPipe_control) &
                          (DisplayLayerEnable_Layer0 | DisplayLayerEnable_Layer1 |
                           DisplayLayerEnable_Layer2 | DisplayLayerEnable_Layer3 |
                           DisplayLayerEnable_Layer4 | DisplayLayerEnable_Video));
    int powered = state[LcdPanelState_powered / 4] != 0;
    if (ours && powered) {
        typedef void (*SetWindow)(u32, u32, u32, u32, u32);
        SetWindow window = *(const SetWindow *)(panel + LcdPanelDescriptor_set_window);
        u32 orientation = panel[LcdPanelDescriptor_orientation];
        if (port)
            REG32(LCD_BASE + LcdRegs_pipe_open) = 0;
        window(orientation, x, y, width, height);
        for (u32 row = 0; row < height; row++)
            for (u32 column = 0; column < width; column++) {
                u32 color = pixel(column, row);
                NATIVE_CALL(LCD_WriteData)((color >> 8 & 0xf800) |
                                           (color >> 5 & 0x7e0) | (color >> 3 & 0x1f));
            }
        /* The panel has every pixel before its clock may stop. */
        while (!(REG32(LCD_BASE + LcdRegs_status) & 2)) {
        }
        if (port) {
            window(orientation, 0, 0, PANEL_WIDTH, PANEL_HEIGHT);
            REG32(LCD_BASE + LcdRegs_pipe_open) = port;
        }
    }
    NATIVE_CALL(LCD_ClockRestore)(clock);
    NATIVE_CALL(Lock_Release)(panel_lock);
    return !ours ? RVX_PANEL_UI : powered ? RVX_PANEL_WRITTEN : RVX_PANEL_OFF;
}

/* 1 on the task that starts the UI, until the bar is full. */
RVX_BOOT static int active(void)
{
    return bar.running && NATIVE_CALL(Kernel_GetCurrentTask_thunk)() == bar.task;
}

/* Moves the bar to `done` of `total` between the pixels `from` and `to`. It
 * never moves back. */
RVX_BOOT static void move(u32 from, u32 to, u32 done, u32 total)
{
    if (done > total)
        done = total;
    u32 fill = (from + (total ? (to - from) * done / total : 0)) & ~1u;
    if (fill <= bar.fill)
        return;
    /* The old right cap becomes fill. */
    u32 x = bar.drawn ? (bar.fill - piece_width(FULL_RIGHT)) & ~1u : 0;
    bar.fill = (uint16_t)fill;
    if (bar.waiting_for_font)
        return;
    u32 end = bar.drawn ? fill : BAR_WIDTH;
    bar.from = (uint16_t)x;
    int written =
        rvx_boot_panel_write(BAR_X + x, BAR_Y, end - x, BAR_HEIGHT, bar_pixel);
    if (written == RVX_PANEL_WRITTEN)
        bar.drawn = 1;
    bar.running = written != RVX_PANEL_UI && fill < BAR_WIDTH;
}

/* Divides the rest of the bar by the time each part should take. */
RVX_BOOT static void plan(u32 artwork_kib, u32 library_kib)
{
    u32 total = 0, sum = 0, from = bar.fill;
    for (u32 i = 0; i < PARTS; i++) {
        u32 kib = i == ARTWORK ? artwork_kib : library_kib;
        total += bar.ms[i] = costs[i].ms + kib / 64 * costs[i].ms_per_mib / 16;
    }
    for (u32 i = 0; i < PARTS; i++) {
        sum += bar.ms[i];
        bar.end[i] = (uint8_t)(from + (BAR_WIDTH - from) * (sum / 16) / (total / 16));
    }
    bar.end[FONTS] = BAR_WIDTH;
    bar.first = (uint8_t)from;
    bar.entered_us = NATIVE_CALL(Clock_GetMicroseconds)();
    bar.planned = 1;
}

RVX_BOOT static u32 start_of(u32 part)
{
    return part ? bar.end[part - 1] : bar.first;
}

/* The time a part took against its estimate gives the speed of this iPod's drive,
 * for the later parts that read files. A short part says too little. */
RVX_BOOT static void leave_part(u32 now)
{
    enum { ONE = 64, SLOWEST = 8 * ONE, FASTEST = ONE / 4, SHORT_MS = 1000 };

    u32 expected = bar.ms[bar.part], took = (now - bar.entered_us) / 1000;
    if (bar.part >= SETUP || expected < SHORT_MS)
        return;
    u32 ratio = took * ONE / expected;
    ratio = ratio > SLOWEST ? SLOWEST : ratio < FASTEST ? FASTEST : ratio;
    for (u32 i = bar.part + 1u; i <= SETUP; i++)
        bar.ms[i] = bar.ms[i] / ONE * ratio;
}

/* The boot has done `done` of `total` of `part`. */
RVX_BOOT static void advance(u32 part, u32 done, u32 total)
{
    NATIVE_CALL(Lock_Acquire)(lock);
    if (!bar.planned)
        plan(0, 0);
    if (part > bar.part) {
        u32 now = NATIVE_CALL(Clock_GetMicroseconds)();
        leave_part(now);
        bar.part = (uint8_t)part;
        bar.entered_us = now;
    }
    if (part == bar.part && bar.running)
        move(start_of(part), bar.end[part], done, total);
    NATIVE_CALL(Lock_Release)(lock);
}

/* After each disk transfer, on Apple's disk task. The import and the steps after
 * it report little, but read the disk all along: the bar moves with the time the
 * part should take. From 7/8 of that time on it slows down, and never reaches the
 * part's end. */
RVX_BOOT static void disk_read(void)
{
    enum { ONE = 1024, LATE = ONE * 7 / 8 };

    if (!bar.running || !bar.planned)
        return;
    u32 ms = (NATIVE_CALL(Clock_GetMicroseconds)() - bar.entered_us) / 1000;
    u32 done = ms * 16 / (bar.ms[bar.part] / 64 + 1);
    if (done > LATE)
        done = LATE + (ONE - LATE) * (done - LATE) / (done - LATE + ONE / 4);
    move(start_of(bar.part), bar.end[bar.part], done, ONE);
}

RVX_BOOT void rvx_boot_progress_extensions(u32 done, u32 total)
{
    u32 pixels = total / 2 < MOST_EXTENSIONS ? total / 2 : MOST_EXTENSIONS;
    if (active())
        move(START, START + pixels, done, total);
}

RVX_BOOT static void layout_added(void)
{
    if (active())
        advance(SCREENS, ++bar.layouts, LAYOUT_CALLS);
}

/* The two stack arguments come behind `next`. */
RVX_BOOT static u32 create_template(u32 context, u32 owner, u32 target, u32 options,
                                    const void *next, u32 view, u32 argument)
{
    if (active())
        advance(TEMPLATES, ++bar.templates, TEMPLATE_CALLS);
    return rvx_next(next, context, owner, target, options, view, argument);
}

/* LoadProgress_Report drops a value of another stage and one past the stage's
 * weight, so the position is read back. The weights are set before the first
 * report; those of Artwork and ITunesDB are the KiB of their files. */
RVX_BOOT static u32 report(u32 progress, u32 stage, u32 value, const void *next)
{
    RVX_BOOT_DATA static const uint8_t parts[] = {
        [LoadProgressStage_Prepare] = ARTWORK,
        [LoadProgressStage_Photos] = ARTWORK,
        [LoadProgressStage_Artwork] = ARTWORK,
        [LoadProgressStage_ITunesDB] = IMPORT,
        [LoadProgressStage_PostImport] = LISTS,
        [LoadProgressStage_ScreenGlyphs] = SETUP,
        [LoadProgressStage_FontGlyphs] = FONTS,
    };
    u32 result = rvx_next(next, progress, stage, value, 0, 0, 0);
    if (!active())
        return result;
    rvx_safe_mode_note();
    /* The resource partition is mounted now. Show the accumulated progress
     * alongside the first line of text, even when the fill has not changed. */
    if (bar.waiting_for_font) {
        NATIVE_CALL(Lock_Acquire)(lock);
        bar.waiting_for_font = 0;
        u32 fill = bar.fill;
        bar.fill = 0;
        move(fill, fill, 0, 0);
        NATIVE_CALL(Lock_Release)(lock);
    }
    const u32 *weights = (const u32 *)(progress + LoadProgress_weights);
    NATIVE_CALL(Lock_Acquire)(lock);
    if (!bar.planned)
        plan(weights[LoadProgressStage_Photos] + weights[LoadProgressStage_Artwork],
             weights[LoadProgressStage_ITunesDB]);
    NATIVE_CALL(Lock_Release)(lock);
    stage = *(const uint8_t *)(progress + LoadProgress_stage);
    if (stage >= sizeof parts)
        return result;
    u32 done = *(const u32 *)(progress + LoadProgress_stage_value);
    u32 weight = weights[stage];
    if (stage < LoadProgressStage_Artwork)
        done = 0;
    /* The import has read its whole file about 1/8 before its end. */
    if (stage == LoadProgressStage_ITunesDB)
        weight += weight / 7;
    advance(parts[stage], done, weight);
    return result;
}

RVX_BOOT_DATA static const struct rvx_hook hooks[] = {
    {RV_CORE_SITE_LoadProgress_Report_entry, (u32)report, 0, RV_HOOK_MODE_FILTER, 0},
    {RV_CORE_SITE_UI_CreateTemplateFromResource_entry, (u32)create_template, 0,
     RV_HOOK_MODE_FILTER, 0},
};

/* The hooked functions run on the UI task until its message loop starts, so none
 * of their calls is open here. */
RVX_BOOT static void finish(void)
{
    on_disk = on_layout = on_end = NULL;
    for (u32 i = 0; i < sizeof hooks / sizeof *hooks; i++)
        rvx_unbind_core(hooks + i);
}

/* UI task, before the extensions load. */
RVX_BOOT void rvx_boot_progress_bind(int safe)
{
    for (u32 i = 0; i < PIECES; i++) {
        u32 bytes = 0;
        const uint8_t *b =
            osos_resource_get(rvx_bank, OSOS_RESOURCE_BMAP, piece_ids[i], &bytes);
        if (!b || bytes < BMap_payload || !rvx_bmap_whole(b))
            return;
        const int32_t *bounds = (const int32_t *)(b + BMap_bounds);
        u32 format = *(const uint16_t *)(b + BMap_format);
        if (bounds[2] - bounds[0] != BAR_HEIGHT || bounds[3] <= bounds[1] ||
            (format != BMapFormat_Indexed8 && format != BMapFormat_BGRA8888))
            return;
        bar.pieces[i] = b;
    }
    bar.task = NATIVE_CALL(Kernel_GetCurrentTask_thunk)();
    NATIVE_CALL(Lock_Init)(lock);
    bar.waiting_for_font = safe;
    bar.running = 1;
    on_disk = disk_read;
    on_layout = layout_added;
    on_end = finish;
    for (u32 i = 0; i < sizeof hooks / sizeof *hooks; i++)
        rvx_bind_core(hooks + i);
    rvx_boot_progress_extensions(0, 0);
}
