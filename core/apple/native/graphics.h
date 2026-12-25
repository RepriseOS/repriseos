/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once

/* Included through osos.h, after native bindings and integer types. */
enum {
    OSOS_RESOURCE_BMAP = Property_Bitmap,
    OSOS_RESOURCE_DRAW = Property_Drawable,
};

static inline void *osos_graphics_construct(void *context)
{
    typedef void *(*fn)(void *);
    return ((fn)ADDR_GraphicsContext_ConstructDefault)(context);
}

static inline void osos_view_bind_graphics(void *view, void *context)
{
    typedef void (*fn)(void *, void *);
    ((fn)ADDR_View_BindGraphicsContext)(view, context);
}

static inline void osos_view_local_rect(void *view, int32_t *rect)
{
    typedef void (*fn)(void *, int32_t *);
    ((fn)ADDR_View_GetLocalContentRect)(view, rect);
}

static inline void osos_view_init_options(const void *descriptor, void *options)
{
    typedef void (*fn)(const void *, void *);
    ((fn)ADDR_View_InitOptionsFromDescriptor)(descriptor, options);
}

static inline void *osos_view_construct(void *view, void *parent, void *target,
                                        const void *options)
{
    typedef void *(*fn)(void *, void *, void *, void *, const void *);
    return ((fn)ADDR_View_Construct)(view, NULL, parent, target, options);
}

typedef void *(*osos_view_factory)(void *, void *, void *, const void *);

static inline void osos_register_view_factory(uint32_t type, osos_view_factory factory)
{
    typedef void (*fn)(uint32_t, osos_view_factory);
    ((fn)ADDR_UI_RegisterViewFactory)(type, factory);
}

/* Drawing colors are byte-order RGBA; COLR resource words are 0x00RRGGBB. */
static inline void osos_surface_fill_rect(void *surface, const void *rect,
                                          const unsigned char *color, uint32_t mode,
                                          void *clip)
{
    typedef void (*fn)(void *, const void *, const unsigned char *, uint32_t, void *);
    ((fn)ADDR_Surface_FillRect)(surface, rect, color, mode, clip);
}

/* Match GraphicsContext_FillRect's origin, surface, mode and clip contract. */
static inline void osos_graphics_fill_rect_unmapped(void *context, const int32_t *rect)
{
    const unsigned char *bytes = context;
    int32_t x = *(const int32_t *)(bytes + GraphicsContext_origin_x);
    int32_t y = *(const int32_t *)(bytes + GraphicsContext_origin_y);
    int32_t translated[] = {rect[0] + y, rect[1] + x, rect[2] + y, rect[3] + x};
    void *surface = *(unsigned char **)(bytes + GraphicsContext_bitmap) + Bitmap_pixels;
    osos_surface_fill_rect(surface, translated, bytes + GraphicsContext_color,
                           bytes[GraphicsContext_mode],
                           (unsigned char *)context + GraphicsContext_clip_top);
}

static inline void osos_graphics_set_color(void *context, const unsigned char *color)
{
    typedef void (*fn)(void *, const unsigned char *);
    ((fn)ADDR_GraphicsContext_SetColor)(context, color);
}

/* Native fonts are borrowed two-word handles resolved from the firmware font cache. */
static inline void osos_font_construct(uint32_t *font, const char *family,
                                       uint32_t size, unsigned char style)
{
    typedef void (*fn)(uint32_t *, const char *, uint32_t, unsigned char);
    ((fn)ADDR_Font_Construct)(font, family, size, style);
}

static inline void osos_graphics_set_font(void *context, const uint32_t *font)
{
    typedef void (*fn)(void *, const uint32_t *);
    ((fn)ADDR_GraphicsContext_SetFont)(context, font);
}

static inline void osos_graphics_set_pen(void *context, int x, int baseline)
{
    typedef void (*fn)(void *, int, int);
    ((fn)ADDR_GraphicsContext_SetTextPen)(context, x, baseline);
}

static inline void osos_graphics_set_mode(void *context, unsigned char mode)
{
    typedef void (*fn)(void *, unsigned char);
    ((fn)ADDR_GraphicsContext_SetDrawMode)(context, mode);
}

static inline void osos_graphics_set_background_color(void *context,
                                                      const unsigned char *color)
{
    typedef void (*fn)(void *, const unsigned char *);
    ((fn)ADDR_GraphicsContext_SetBackgroundColor)(context, color);
}

static inline void osos_graphics_draw_text(void *context, const char *text)
{
    typedef void (*fn)(void *, const char *);
    ((fn)ADDR_GraphicsContext_DrawUtf8)(context, text);
}

static inline int osos_graphics_text_width(void *context, const char *text)
{
    typedef int (*fn)(void *, const char *);
    return ((fn)ADDR_GraphicsContext_MeasureUtf8)(context, text);
}

static inline int osos_graphics_font_ascent(void *context)
{
    typedef int (*fn)(void *);
    return ((fn)ADDR_GraphicsContext_GetFontAscent)(context);
}

static inline int osos_graphics_font_descent(void *context)
{
    typedef int (*fn)(void *);
    return ((fn)ADDR_GraphicsContext_GetFontDescent)(context);
}

static inline void osos_ui_invalidate(void)
{
    typedef unsigned char *(*root_fn)(void);
    typedef void (*invalidate_fn)(void *, const void *);
    unsigned char *root = ((root_fn)ADDR_UI_GetRootView)();
    if (root)
        ((invalidate_fn)ADDR_View_InvalidateRect)(root, root + View_bounds);
}

/* Invalidates one rectangle {top, left, bottom, right} in the root's space. */
static inline void osos_ui_invalidate_rect(const int32_t *rect)
{
    typedef unsigned char *(*root_fn)(void);
    typedef void (*invalidate_fn)(void *, const void *);
    unsigned char *root = ((root_fn)ADDR_UI_GetRootView)();
    if (root)
        ((invalidate_fn)ADDR_View_InvalidateRect)(root, rect);
}
