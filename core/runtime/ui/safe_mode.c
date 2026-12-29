/* SPDX-License-Identifier: GPL-3.0-only */

/* Safe Mode: the start without extensions, with Previous held.
 *
 * Its name stands under the boot logo's progress bar until the UI's first
 * frame. Apple's fonts are on the resource partition, which
 * Library_LoadDatabases mounts before the first progress report. A font asked
 * for earlier is missing, and Apple does not look for the files again.
 *
 * From the UI's first message on, a label at the bottom of the screen shows the
 * name. The label is a surface of its own on display layer 4, in front of the
 * other layers, so no screen draws it. Apple's firmware uses the layer for its
 * debug strip alone, and the label leaves it to the strip. Developer Tools uses
 * it too, and does not run here.
 *
 * All of this is start-up code. The label's surface and the pointer to the
 * start-up code stay. */

#include "runtime/internal.h"
#include "runtime/services/text.h"
#include "osos.h"
#include "osos-2.0.5.h"
#include "rv_api.h"

enum { SCREEN_WIDTH = 320, SCREEN_HEIGHT = 240 };

/* The first row of the boot text, below the bar. */
enum { NOTE_Y = 202 };

enum {
    FONT_SIZE = 0x3a, /* RES_Font_BoldSmall */
    TEXT_WIDTH = 240, /* text wider than this is clipped */
    TEXT_HEIGHT = 28,
};

enum { LAYER = 4, LCD_OUTPUT = 0, PAD_X = 6, PAD_Y = 2, CORNER = 4 };

/* On the iPod the layer ignores the alpha byte. Black shows the screen below, and
 * every other color covers it. */
#define CLEAR 0x00000000u
#define LABEL_GREY 0x30u

/* Opacity bytes, `width` per row. */
struct ink {
    uint8_t *bytes;
    int width, height;
};

RVX_BOOT_STATE static struct ink note;
RVX_BOOT_STATE static uint8_t note_due;

RVX_BOOT static uintptr_t method(void *object, u32 offset)
{
    return RV_FIELD(RV_FIELD(object, 0, void *), offset, uintptr_t);
}

/* A scalable font draws only the characters built into its strikes. */
RVX_BOOT static void build(void *f, const char *text)
{
    if (!((int (*)(void *))method(f, Font_uses_glyph_set_method))(f) ||
        !((int (*)(void *))method(f, Font_open_method))(f))
        return;
    void *set = ((void *(*)(void *))method(f, Font_glyph_set_method))(f);
    if (!set)
        return;
    NATIVE_CALL(BitSet_AddUtf8)(set, text);
    u32 built = 0;
    ((int (*)(void *, u32, u32 *))method(f, Font_build_glyphs_method))(
        f, GlyphStrikeKind_Append, &built);
    NATIVE_CALL(FontCache_BuildAllGlyphs)(GlyphStrikeKind_Append);
}

/* `text` as opacity, cropped to its ink and an even width. 0 without the font or
 * memory. The caller frees the bytes. */
RVX_BOOT static int render(const char *text, struct ink *out)
{
    enum { PIXELS = TEXT_WIDTH * TEXT_HEIGHT };

    typedef void *(*Unary)(void *);
    typedef void *(*Source)(void *, void *, const void *);

    u32 font[2];
    osos_font_construct(font, "Helvetica", FONT_SIZE, 1);
    void *f = (void *)(font[0] & ~1u); /* bit 0 is the style */
    if (!f)
        return 0;
    build(f, text);
    uint8_t *b = osos_import_alloc(BMap_payload + PIXELS * 4);
    if (!b)
        return 0;
    NATIVE_CALL(Memory_Zero)(b, BMap_payload);
    RV_FIELD(b, BMap_format, uint16_t) = BMapFormat_BGRA8888;
    RV_FIELD(b, BMap_stride, uint16_t) = TEXT_WIDTH * 4;
    RV_FIELD(b, BMap_depth, uint16_t) = 32;
    RV_FIELD(b, BMap_bounds + 8, int32_t) = TEXT_HEIGHT;
    RV_FIELD(b, BMap_bounds + 12, int32_t) = TEXT_WIDTH;
    RV_FIELD(b, BMap_payload_bytes, u32) = PIXELS * 4;
    uint8_t *pixels = b + BMap_payload;
    for (int i = 0; i < PIXELS * 4; i++)
        pixels[i] = 0xff;

    u32 bitmap[Bitmap_bytes / 4], context[GraphicsContext_bytes / 4];
    ((Unary)ADDR_Bitmap_Construct)(bitmap);
    ((Source)ADDR_GraphicsContext_InitFromBitmapResource)(context, bitmap, b);
    RVX_BOOT_DATA static const uint8_t black[4] = {0, 0, 0, 0xff};
    osos_graphics_set_font(context, font);
    osos_graphics_set_color(context, black);
    osos_graphics_set_mode(context, GraphicsDrawMode_Text);
    osos_graphics_set_pen(context, 2, 2 + osos_graphics_font_ascent(context));
    osos_graphics_draw_text(context, text);
    ((Unary)ADDR_GraphicsContext_Destroy)(context);
    ((Unary)ADDR_Bitmap_Destroy)(bitmap);

    /* In place: each byte goes at or before the pixel it comes from. */
    int left = TEXT_WIDTH, right = -1, top = TEXT_HEIGHT, bottom = -1;
    for (int i = 0; i < PIXELS; i++) {
        int x = i % TEXT_WIDTH, y = i / TEXT_WIDTH;
        if (!(b[i] = 0xff - pixels[i * 4 + 1]))
            continue;
        left = x < left ? x : left;
        right = x > right ? x : right;
        top = y < top ? y : top;
        bottom = y;
    }
    if (right < 0) {
        osos_import_free(b);
        return 0;
    }
    left &= ~1;
    out->bytes = b;
    out->width = (right - left + 2) & ~1;
    out->height = bottom - top + 1;
    for (int y = 0; y < out->height; y++)
        for (int x = 0; x < out->width; x++)
            b[y * out->width + x] = b[(top + y) * TEXT_WIDTH + left + x];
    return 1;
}

/* White text on the logo picture, which is close to one colour down here. */
RVX_BOOT static u32 note_pixel(u32 x, u32 y)
{
    u32 alpha = (u32)note.bytes[y * (u32)note.width + x] << 24;
    return rvx_boot_blend(0xff4b545bu - (y >> 3) * 0x010101u, alpha | 0xffffffu);
}

/* Whether (x, y) is outside a corner of CORNER pixels at the top of a label. */
RVX_BOOT static int outside(int x, int y, int width)
{
    int dx = x < CORNER            ? CORNER - x
             : x >= width - CORNER ? x - (width - CORNER) + 1
                                   : 0;
    int dy = y < CORNER ? CORNER - y : 0;
    return dx && dy &&
           (2 * dx - 1) * (2 * dx - 1) + (2 * dy - 1) * (2 * dy - 1) >
               4 * CORNER * CORNER;
}

RVX_BOOT static void show_label(void)
{
    if (note.bytes)
        osos_import_free(note.bytes);
    void *layer = NATIVE_CALL(GraniteLayerManager_GetLayer)(
        NATIVE_CALL(GraniteLayerManager_Get)(LCD_OUTPUT), LAYER);
    struct ink ink;
    /* A surface here is the debug strip's. */
    if (RV_FIELD(layer, DisplayLayer_draw_surface, void *) ||
        !render(rvx_text(NULL, CORE_TEXT(startup, safe_mode)), &ink))
        return;
    int width = (ink.width + 2 * PAD_X + 15) & ~15, height = ink.height + 2 * PAD_Y;
    u32 config[(DisplayLayerConfig_aspect_height + 4) / 4] = {0};
    /* Leaves has_aspect and the words behind it alone. */
    NATIVE_CALL(DisplayLayerConfig_Init)(config);
    RV_FIELD(config, DisplayLayerConfig_format, uint8_t) = DisplayLayerFormat_ARGB8888;
    RV_FIELD(config, DisplayLayerConfig_buffers, uint8_t) = DisplayLayerBuffers_One;
    RV_FIELD(config, DisplayLayerConfig_x, u32) = (u32)(SCREEN_WIDTH - width) / 2;
    RV_FIELD(config, DisplayLayerConfig_y, u32) = (u32)(SCREEN_HEIGHT - height);
    RV_FIELD(config, DisplayLayerConfig_width, u32) = (u32)width;
    RV_FIELD(config, DisplayLayerConfig_height, u32) = (u32)height;
    RV_FIELD(config, DisplayLayerConfig_stride, u32) = (u32)width;
    RV_FIELD(config, DisplayLayerConfig_rows, u32) = (u32)height;
    if (NATIVE_CALL(DisplayLayer_Configure)(layer, config) ||
        NATIVE_CALL(DisplayLayer_AllocateSurfaces)(layer, 0))
        goto done;
    void *surface = RV_FIELD(layer, DisplayLayer_draw_surface, void *);
    u32 *pixels =
        NATIVE_CALL(DisplaySurface_GetPlane)(surface, DisplaySurfacePlane_ARGB8888);
    if (!pixels) {
        /* A surface without memory for its pixels has no working lock. The
         * display would block on it. */
        RV_FIELD(layer, DisplayLayer_draw_surface, void *) = NULL;
        RV_FIELD(layer, DisplayLayer_pending_surface, void *) = NULL;
        goto done;
    }
    for (int y = 0; y < height; y++)
        for (int x = 0; x < width; x++) {
            int tx = x - (width - ink.width) / 2, ty = y - PAD_Y;
            u32 alpha = tx >= 0 && tx < ink.width && ty >= 0 && ty < ink.height
                            ? ink.bytes[ty * ink.width + tx]
                            : 0;
            u32 grey = LABEL_GREY + (0xff - LABEL_GREY) * alpha / 255;
            pixels[y * width + x] =
                outside(x, y, width) ? CLEAR : 0xff000000u | grey * 0x010101u;
        }
    NATIVE_CALL(DisplayLayer_SetSurface)(layer, surface);
done:
    osos_import_free(ink.bytes);
}

/* What stays in memory: the call of the start-up code at the UI's first message. */
static void (*at_menu)(void);

void rvx_safe_mode_menu(void)
{
    if (at_menu)
        at_menu();
    at_menu = NULL;
}

/* UI task, in place of the extensions' start. */
RVX_BOOT void rvx_safe_mode_start(void)
{
    at_menu = show_label;
    note_due = 1;
}

/* UI task, at each progress report. */
RVX_BOOT void rvx_safe_mode_note(void)
{
    if (!note_due)
        return;
    if (!note.bytes && !render(rvx_text(NULL, CORE_TEXT(startup, safe_mode)), &note)) {
        note_due = 0;
        return;
    }
    /* With the panel off, the next report tries again. */
    if (rvx_boot_panel_write((u32)(SCREEN_WIDTH - note.width) / 2, NOTE_Y,
                             (u32)note.width, (u32)note.height,
                             note_pixel) == RVX_PANEL_OFF)
        return;
    note_due = 0;
    osos_import_free(note.bytes);
    note.bytes = NULL;
}
