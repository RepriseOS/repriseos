/* SPDX-License-Identifier: GPL-3.0-only */

/* The drawn moves of rv_transitions.h that keep a picture flat. */

#pragma GCC optimize("O2")
#ifdef __arm__
#pragma GCC target("arm")
#endif
#include "pixels.h"

union scratch scratch;

static inline void copy(u32 *out, const u32 *in, int pixels)
{
    __builtin_memcpy(out, in, (u32)pixels * 4);
}

/* `from` in the size `w` x `h` with its middle at (cx, cy), over what is there. */
static void scaled(Frame f, const u32 *from, int cx, int cy, int w, int h, u32 weight)
{
    if (w < 1 || h < 1)
        return;
    int left = cx - w / 2, top = cy - h / 2;
    int across = (f->width << 16) / w, down = (f->height << 16) / h;
    int first = within(left, 0, f->width), end = within(left + w, 0, f->width);
    for (int y = within(top, 0, f->height); y < top + h && y < f->height; y++) {
        const u32 *in = from + (((y - top) * down) >> 16) * f->stride;
        u32 *out = f->out + y * f->stride;
        int u = (first - left) * across;
        if (weight >= OPAQUE)
            for (int x = first; x < end; x++, u += across)
                out[x] = in[u >> 16];
        else
            for (int x = first; x < end; x++, u += across)
                out[x] = blend(out[x], in[u >> 16], weight);
    }
}

/* `from` in `size`, WHOLE for its own, over the whole picture. Its edge goes on. */
static void scaled_full(Frame f, const u32 *from, int size, u32 weight)
{
    int16_t *column = scratch.column;
    int cx = f->width / 2, cy = f->height / 2;
    for (int x = 0; x < f->width; x++)
        column[x] = (int16_t)within(cx + (x - cx) * WHOLE / size, 0, f->width - 1);
    for (int y = 0; y < f->height; y++) {
        const u32 *in =
            from + within(cy + (y - cy) * WHOLE / size, 0, f->height - 1) * f->stride;
        u32 *out = f->out + y * f->stride;
        for (int x = 0; x < f->width; x++)
            out[x] =
                weight >= OPAQUE ? in[column[x]] : blend(out[x], in[column[x]], weight);
    }
}

/* Each line gets its share of the picture above. */
static void draw_shares(Frame f)
{
    int last = length(f) - 1, rows = upright(f), turn = mirrored(f);
    for (int y = 0; y < f->height; y++) {
        const u32 *below = f->below + y * f->stride, *above = f->above + y * f->stride;
        u32 *out = f->out + y * f->stride;
        for (int x = 0; x < f->width; x++) {
            int i = rows ? y : x;
            u32 w = scratch.share[turn ? last - i : i];
            out[x] = !w            ? below[x]
                     : w >= OPAQUE ? above[x]
                                   : blend(below[x], above[x], w);
        }
    }
}

void rv_move_wipe(Frame f)
{
    enum { SOFT = 48 };

    int count = length(f), edge = (count + SOFT) * f->progress >> 10;
    for (int i = 0; i < count; i++)
        scratch.share[i] =
            (uint16_t)within((edge - (count - 1 - i)) * OPAQUE / SOFT, 0, OPAQUE);
    draw_shares(f);
}

void rv_move_blinds(Frame f)
{
    enum { SLAT = 40 };

    int count = length(f), open = (SLAT * f->progress + WHOLE - 1) >> 10;
    for (int i = 0; i < count; i++)
        scratch.share[i] = (count - 1 - i) % SLAT < open ? OPAQUE : 0;
    draw_shares(f);
}

void rv_move_cross_fade(Frame f)
{
    u32 weight = (u32)f->progress >> 2;
    for (int y = 0; y < f->height; y++) {
        const u32 *below = f->below + y * f->stride, *above = f->above + y * f->stride;
        u32 *out = f->out + y * f->stride;
        for (int x = 0; x < f->width; x++)
            out[x] =
                below[x] == above[x] ? below[x] : blend(below[x], above[x], weight);
    }
}

void rv_move_fade_through(Frame f)
{
    int p = f->progress, second = p >= WHOLE / 2;
    const u32 *from = second ? f->above : f->below;
    u32 weight = (u32)(second ? WHOLE - p : p) >> 1;
    u32 color = rv_gfx_color(RV_COLOR_ROLE_BACKGROUND);
    for (int y = 0; y < f->height; y++)
        for (int x = 0; x < f->width; x++)
            f->out[y * f->stride + x] = blend(from[y * f->stride + x], color, weight);
}

void rv_move_zoom(Frame f)
{
    const struct rv_rect *r = &f->move->rect;
    int p = f->progress, w = f->width, h = f->height;
    int spot = r->width > 0 && r->height > 0;
    u32 light = dimmed(p);
    for (int y = 0; y < h; y++) {
        const u32 *in = f->below + y * f->stride;
        u32 *out = f->out + y * f->stride;
        if (!spot)
            copy(out, in, w);
        else
            for (int x = 0; x < w; x++)
                out[x] = darker(in[x], light);
    }
    if (!spot) {
        int size = (WHOLE + p) / 2;
        scaled(f, f->above, w / 2, h / 2, w * size >> 10, h * size >> 10, (u32)p >> 2);
        return;
    }
    int cx = r->x + r->width / 2, cy = r->y - f->top + r->height / 2;
    scaled(f, f->above, cx + ((w / 2 - cx) * p >> 10), cy + ((h / 2 - cy) * p >> 10),
           r->width + ((w - r->width) * p >> 10),
           r->height + ((h - r->height) * p >> 10), p < OPAQUE ? (u32)p : OPAQUE);
}

void rv_move_zoom_through(Frame f)
{
    int p = f->progress;
    scaled_full(f, f->above, 820 + p / 5, OPAQUE);
    if (p < WHOLE - 4)
        scaled_full(f, f->below, WHOLE + p / 2, OPAQUE - ((u32)p >> 2));
}

void rv_move_card(Frame f)
{
    int p = f->progress, size = WHOLE - p / 8, w = f->width, h = f->height;
    int rows = upright(f), away = length(f) - (length(f) * p >> 10);
    int way = mirrored(f) ? -away : away, dx = rows ? 0 : way, dy = rows ? way : 0;
    int first = within(dx, 0, w), end = within(w + dx, 0, w);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            f->out[y * f->stride + x] = BACKDROP;
    scaled(f, f->below, w / 2, h / 2, w * size >> 10, h * size >> 10, OPAQUE);
    for (int y = 0; y < h; y++) {
        u32 *out = f->out + y * f->stride, light = dimmed(p);
        int ahead = !rows ? SHADOW : dy > 0 ? dy - 1 - y : y - (h + dy);
        if (ahead >= 0 && ahead < SHADOW)
            light = light * shadow(ahead, h - away) >> 8;
        if (y < dy || y >= h + dy || !rows)
            for (int x = 0; x < w; x++)
                out[x] = darker(out[x], light);
        for (int i = 0; !rows && i < SHADOW; i++) {
            int x = dx > 0 ? dx - 1 - i : end + i;
            if (x >= 0 && x < w)
                out[x] = darker(out[x], shadow(i, w - away));
        }
        if (y >= dy && y < h + dy && end > first)
            copy(out + first, f->above + (y - dy) * f->stride + first - dx,
                 end - first);
    }
}

void rv_move_iris(Frame f)
{
    enum { RADIUS = 200, SOFT = 24 }; /* to the corners of the display */

    int cx = f->width / 2, cy = f->height / 2, r = RADIUS * f->progress >> 10, x = 0;
    for (int y = 0; y < f->height; y++) {
        const u32 *below = f->below + y * f->stride, *above = f->above + y * f->stride;
        u32 *out = f->out + y * f->stride;
        int d = y - cy, left = r * r - d * d;
        copy(out, below, f->width);
        if (left <= 0)
            continue;
        while (x > 0 && x * x > left)
            x--;
        while ((x + 1) * (x + 1) <= left)
            x++;
        int first = within(cx - x, 0, f->width), end = within(cx + x, 0, f->width);
        copy(out + first, above + first, end - first);
        /* The pixels on the circle: their share comes from the distance to it. */
        for (int side = 0; side < 2; side++)
            for (int i = -1; i < SOFT; i++) {
                int dx = x + i, at = side ? cx + dx : cx - 1 - dx;
                int share = (left - dx * dx) * 128 / r + 128;
                if (share <= 0)
                    break;
                if (at >= 0 && at < f->width && share < OPAQUE)
                    out[at] = blend(below[at], above[at], (u32)share);
            }
    }
}

void rv_move_dissolve(Frame f)
{
    static const uint8_t order[16] = {0, 8,  2, 10, 12, 4, 14, 6,
                                      3, 11, 1, 9,  15, 7, 13, 5};
    for (int y = 0; y < f->height; y++)
        for (int x = 0; x < f->width; x++) {
            int turn = order[(y >> 2 & 3) * 4 + (x >> 2 & 3)] * 64 + 32,
                at = y * f->stride + x;
            f->out[at] = (f->progress > turn ? f->above : f->below)[at];
        }
}

const struct rvx_library rvx_library __attribute__((used, section(".rvx.overlay"))) = {
    RVX_LIBRARY_MAGIC, rvx_library_exports, NULL, NULL, NULL};
