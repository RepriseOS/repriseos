/* SPDX-License-Identifier: GPL-3.0-only */
/* What rv_gfx_read answers outside a draw and for a rectangle beyond the clip. */
#include <assert.h>
/* The firmware's addresses fit 32 bits, the host's do not. */
#pragma GCC diagnostic ignored "-Wpragmas"
#pragma GCC diagnostic ignored "-Wunknown-warning-option"
#pragma GCC diagnostic ignored "-Wint-to-pointer-cast"
#pragma GCC diagnostic ignored "-Wint-to-void-pointer-cast"
#pragma GCC diagnostic ignored "-Wpointer-to-int-cast"
#pragma GCC diagnostic ignored "-Wvoid-pointer-to-int-cast"
#define _Static_assert(...)
#include "osos-2.0.5.h"
/* A pointer takes two words on the host: these two move behind the rest. */
#undef Bitmap_pixels
#define Bitmap_pixels Bitmap_bytes
#undef GraphicsContext_bitmap
#define GraphicsContext_bitmap ((GraphicsContext_bytes + 7) / 8 * 8)
#include "../../../core/runtime/ui/graphics.c"
#undef _Static_assert

struct frame *rvx_drawing;
void rvx_want_glyphs(unsigned font, const char *text)
{
    (void)font, (void)text;
}
rv_color rvx_role_color(uint8_t role) { return role; }

const void *rvx_drawn_bitmap(const struct bitmap *bitmap, u32 *size)
{
    (void)bitmap, (void)size;
    return NULL;
}

u32 rvx_site_call(u32 id, u32 a, u32 b, u32 c)
{
    (void)id, (void)a, (void)b, (void)c;
    return 0;
}

enum { WIDTH = 8, HEIGHT = 6, LEFT = 1, TOP = 2 };

static uint16_t surface[HEIGHT][WIDTH];
static uint32_t deep[HEIGHT][WIDTH];
static uint64_t bitmap_block[Bitmap_bytes / 8 + 2], context_block[GraphicsContext_bytes / 8 + 3];

static void target(void *pixels, uint32_t stride, uint32_t format)
{
    uint8_t *b = (uint8_t *)bitmap_block, *c = (uint8_t *)context_block;
    RV_FIELD(b, Bitmap_pixels, void *) = pixels;
    RV_FIELD(b, Bitmap_stride, uint32_t) = stride;
    RV_FIELD(b, Bitmap_format, uint32_t) = format;
    RV_FIELD(c, GraphicsContext_bitmap, void *) = b;
    RV_FIELD(c, GraphicsContext_origin_x, int32_t) = LEFT;
    RV_FIELD(c, GraphicsContext_origin_y, int32_t) = TOP;
    /* The clip: columns 1 to 5 and rows 2 to 5 of the surface. */
    RV_FIELD(c, GraphicsContext_clip_top, int32_t) = 2;
    RV_FIELD(c, GraphicsContext_clip_left, int32_t) = 1;
    RV_FIELD(c, GraphicsContext_clip_bottom, int32_t) = 5;
    RV_FIELD(c, GraphicsContext_clip_right, int32_t) = 5;
}

static int read_at(int x, int y, int width, int height, uint16_t *out)
{
    return rv_gfx_read(&(struct rv_rect){(int16_t)x, (int16_t)y, (int16_t)width,
                                         (int16_t)height},
                       out);
}

int main(void)
{
    static const int32_t bounds[4] = {0, 0, HEIGHT - TOP, WIDTH - LEFT};
    uint16_t out[4] = {1, 1, 1, 1};
    for (int y = 0; y < HEIGHT; y++)
        for (int x = 0; x < WIDTH; x++) {
            surface[y][x] = (uint16_t)(y * 16 + x);
            deep[y][x] = 0xff000000u | (uint32_t)(x << 19 | y << 10);
        }
    target(surface, sizeof surface[0], BMapFormat_RGB565);
    assert(read_at(0, 0, 2, 2, out) == RV_BAD_CONTEXT && out[0] == 1);

    rvx_begin_draw(context_block, bounds);
    assert(rv_gfx_clip()->width == 4 && rv_gfx_clip()->height == 3);
    assert(read_at(2, 1, 2, 2, out) == RV_OK);
    assert(out[0] == surface[3][3] && out[1] == surface[3][4] &&
           out[2] == surface[4][3] && out[3] == surface[4][4]);

    /* One pixel outside on each side copies nothing. */
    out[0] = 1;
    assert(read_at(-1, 0, 2, 2, out) == RV_BAD_ARGUMENT);
    assert(read_at(0, -1, 2, 2, out) == RV_BAD_ARGUMENT);
    assert(read_at(3, 0, 2, 2, out) == RV_BAD_ARGUMENT);
    assert(read_at(0, 2, 2, 2, out) == RV_BAD_ARGUMENT);
    assert(out[0] == 1);

    target(deep, sizeof deep[0], BMapFormat_BGRA8888);
    assert(read_at(2, 1, 1, 1, out) == RV_OK && out[0] == (3 << 11 | 3 << 5));
    target(surface, sizeof surface[0], BMapFormat_Mask8);
    assert(read_at(2, 1, 1, 1, out) == RV_BAD_ARGUMENT);
    rvx_end_draw();
    assert(read_at(2, 1, 1, 1, out) == RV_BAD_CONTEXT);
    return 0;
}
