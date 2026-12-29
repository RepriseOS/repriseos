/* SPDX-License-Identifier: GPL-3.0-only */

/* The drawn moves of rv_transitions.h that keep a picture flat. */

#pragma GCC optimize("O2")
#ifdef __arm__
#pragma GCC target("arm")
#endif
#include "pixels.h"

union scratch scratch;

/* `pixels` of one row from line `i` on, where line 0 is the farthest from the edge. */
static inline void copy_lines(Frame f, u32 *out, const u32 *in, int i, int pixels)
{
    int x = mirrored(f) ? f->width - i - pixels : i;
    copy(out + x, in + x, pixels);
}

static void mix(u32 *out, const u32 *below, const u32 *above, int pixels, u32 weight)
{
    u32 last_below = 0, last_above = 0, made = 0xff000000;
    for (int x = 0; x < pixels; x++) {
        u32 b = below[x], a = above[x];
        if (b != last_below || a != last_above) {
            ONLY_WHEN_NEW();
            last_below = b;
            last_above = a;
            made = blend(b, a, weight);
        }
        out[x] = made;
    }
}

void rv_move_wipe(Frame f)
{
    enum { SOFT = 48 };

    int count = length(f), edge = (count + SOFT) * f->progress >> 10, last = count - 1;
    int turn = mirrored(f), rows = upright(f);
    /* The lines before `soft` show the canvas below, the ones from `full` on the other. */
    int soft = within(count - edge, 0, count),
        full = within(last - edge + SOFT, soft, count);
    for (int i = soft; i < full; i++)
        scratch.share[i] = (uint16_t)((edge - (last - i)) * OPAQUE / SOFT);
    for (int y = 0; y < f->height; y++) {
        const u32 *below = f->below + y * f->stride, *above = f->above + y * f->stride;
        u32 *out = f->out + y * f->stride;
        if (rows) {
            int i = turn ? last - y : y;
            if (i >= soft && i < full)
                mix(out, below, above, f->width, scratch.share[i]);
            else
                copy(out, i < soft ? below : above, f->width);
            continue;
        }
        copy_lines(f, out, below, 0, soft);
        for (int i = soft; i < full; i++) {
            int x = turn ? last - i : i;
            out[x] = blend(below[x], above[x], scratch.share[i]);
        }
        copy_lines(f, out, above, full, count - full);
    }
}

void rv_move_blinds(Frame f)
{
    enum { SLAT = 40 };

    int count = length(f), open = (SLAT * f->progress + WHOLE - 1) >> 10;
    int turn = mirrored(f), rows = upright(f);
    for (int y = 0; y < f->height; y++) {
        const u32 *below = f->below + y * f->stride, *above = f->above + y * f->stride;
        u32 *out = f->out + y * f->stride;
        if (rows) {
            copy(out, (turn ? y : count - 1 - y) % SLAT < open ? above : below,
                 f->width);
            continue;
        }
        for (int end = count; end > 0; end -= SLAT) {
            int middle = within(end - open, 0, end), first = within(end - SLAT, 0, end);
            copy_lines(f, out, above, middle, end - middle);
            copy_lines(f, out, below, first, middle - first);
        }
    }
}

void rv_move_cross_fade(Frame f)
{
    for (int y = 0; y < f->height; y++)
        mix(f->out + y * f->stride, f->below + y * f->stride, f->above + y * f->stride,
            f->width, (u32)f->progress >> 2);
}

void rv_move_fade_through(Frame f)
{
    int p = f->progress, second = p >= WHOLE / 2;
    const u32 *from = second ? f->above : f->below;
    u32 weight = (u32)(second ? WHOLE - p : p) >> 1;
    u32 color = rv_gfx_color(RV_COLOR_ROLE_BACKGROUND);
    for (int y = 0; y < f->height; y++)
        tint(f->out + y * f->stride, from + y * f->stride, f->width, color, weight);
}

/* `above` from `u` on, `across` further per pixel, in 1/65536. */
static void mix_scaled(u32 *out, const u32 *below, const u32 *above, int pixels, int u,
                       int across, u32 rest, u32 weight)
{
    u32 last_below = 0, last_above = 0, made = 0xff000000;
    for (int x = 0; x < pixels; x++, u += across) {
        u32 b = below[x], a = above[u >> 16];
        if (b != last_below || a != last_above) {
            ONLY_WHEN_NEW();
            last_below = b;
            last_above = a;
            made = sum(b, rest, a, weight);
        }
        out[x] = made;
    }
}

void rv_move_zoom(Frame f)
{
    const struct rv_rect *r = &f->move->rect;
    int p = f->progress, width = f->width, height = f->height;
    int w, h, cx = width / 2, cy = height / 2;
    u32 light = OPAQUE, weight;
    if (r->width > 0 && r->height > 0) {
        int x = r->x + r->width / 2, y = r->y - f->top + r->height / 2;
        light = dimmed(p);
        weight = p < OPAQUE ? (u32)p : OPAQUE;
        cx = x + ((cx - x) * p >> 10);
        cy = y + ((cy - y) * p >> 10);
        w = r->width + ((width - r->width) * p >> 10);
        h = r->height + ((height - r->height) * p >> 10);
    } else {
        int size = (WHOLE + p) / 2;
        weight = (u32)p >> 2;
        w = width * size >> 10;
        h = height * size >> 10;
    }
    if (w < 1 || h < 1)
        w = h = 0;
    int left = cx - w / 2, top = cy - h / 2;
    int across = w ? (width << 16) / w : 0, down = h ? (height << 16) / h : 0;
    int first = within(left, 0, width), end = within(left + w, first, width);
    u32 rest = (OPAQUE - weight) * light >> 8;
    for (int y = 0; y < height; y++) {
        const u32 *below = f->below + y * f->stride;
        u32 *out = f->out + y * f->stride;
        if (y < top || y >= top + h) {
            shade(out, below, width, light);
            continue;
        }
        const u32 *above = f->above + (((y - top) * down) >> 16) * f->stride;
        int u = (first - left) * across;
        shade(out, below, first, light);
        if (weight >= OPAQUE)
            for (int x = first; x < end; x++, u += across)
                out[x] = above[u >> 16];
        else
            mix_scaled(out + first, below + first, above, end - first, u, across, rest,
                       weight);
        shade(out + end, below + end, width - end, light);
    }
}

void rv_move_zoom_through(Frame f)
{
    int p = f->progress, width = f->width, height = f->height;
    int sizes[2] = {820 + p / 5, WHOLE + p / 2}, cx = width / 2, cy = height / 2;
    u32 weight = p < WHOLE - 4 ? OPAQUE - ((u32)p >> 2) : 0; /* of the one below */
    for (int x = 0; x < width; x++)
        for (int i = 0; i < 2; i++)
            scratch.column[x][i] =
                (uint16_t)within(cx + (x - cx) * WHOLE / sizes[i], 0, width - 1);
    for (int y = 0; y < height; y++) {
        const u32 *in[2];
        for (int i = 0; i < 2; i++)
            in[i] = (i ? f->below : f->above) +
                    within(cy + (y - cy) * WHOLE / sizes[i], 0, height - 1) * f->stride;
        const u32 *above = in[0], *below = in[1];
        u32 *out = f->out + y * f->stride;
        const uint16_t *column = scratch.column[0];
        u32 last_below = 0, last_above = 0, made = 0xff000000;
        for (int x = 0; x < width; x++, column += 2) {
            u32 a = above[column[0]], b = below[column[1]];
            if (b != last_below || a != last_above) {
                ONLY_WHEN_NEW();
                last_below = b;
                last_above = a;
                made = blend(a, b, weight);
            }
            out[x] = made;
        }
    }
}

void rv_move_card(Frame f)
{
    int p = f->progress, size = WHOLE - p / 8, width = f->width, height = f->height;
    int rows = upright(f), turn = mirrored(f), count = length(f);
    int there = count * p >> 10, away = count - there; /* pixels of the card */
    int w = width * size >> 10, h = height * size >> 10;
    int left = width / 2 - w / 2, top = height / 2 - h / 2;
    int across = w ? (width << 16) / w : 0, down = h ? (height << 16) / h : 0;
    /* What the card leaves of a row, and where the card starts. */
    int bare = !rows && turn ? there : 0, end = rows || turn ? width : away;
    int first = within(left, bare, end), last = within(left + w, first, end);
    for (int y = 0; y < height; y++) {
        u32 *out = f->out + y * f->stride, light = dimmed(p);
        if (rows) {
            int ahead = turn ? y - there : away - 1 - y;
            if (ahead < 0) {
                copy(out, f->above + (turn ? y + away : y - away) * f->stride, width);
                continue;
            }
            light = light * shadow(ahead, there) >> 8;
        }
        u32 backdrop = darker(BACKDROP, light);
        if (y < top || y >= top + h) {
            fill(out + bare, backdrop, end - bare);
        } else {
            const u32 *in = f->below + (((y - top) * down) >> 16) * f->stride;
            int u = (first - left) * across;
            fill(out + bare, backdrop, first - bare);
            u32 before = 0, made = 0xff000000;
            for (int x = first; x < last; x++, u += across) {
                u32 c = in[u >> 16];
                if (c != before) {
                    ONLY_WHEN_NEW();
                    before = c;
                    made = darker(c, light);
                }
                out[x] = made;
            }
            fill(out + last, backdrop, end - last);
        }
        if (rows)
            continue;
        for (int i = 0; i < SHADOW && i < end - bare; i++) {
            int x = turn ? bare + i : end - 1 - i;
            out[x] = darker(out[x], shadow(i, there));
        }
        const u32 *above = f->above + y * f->stride;
        if (turn)
            copy(out, above + away, there);
        else
            copy(out + away, above, there);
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
        if (left <= 0) {
            copy(out, below, f->width);
            continue;
        }
        while (x > 0 && x * x > left)
            x--;
        while ((x + 1) * (x + 1) <= left)
            x++;
        int first = within(cx - x, 0, f->width), end = within(cx + x, 0, f->width);
        copy(out, below, first);
        copy(out + first, above + first, end - first);
        copy(out + end, below + end, f->width - end);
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
    for (int y = 0; y < f->height; y++) {
        const u32 *from[4];
        u32 *out = f->out + y * f->stride;
        for (int i = 0; i < 4; i++)
            from[i] = (f->progress > order[(y >> 2 & 3) * 4 + i] * 64 + 32 ? f->above
                                                                           : f->below) +
                      y * f->stride;
        int x = 0;
        for (; x + 4 <= f->width; x += 4)
            copy(out + x, from[x >> 2 & 3] + x, 4);
        for (; x < f->width; x++)
            out[x] = from[x >> 2 & 3][x];
    }
}

const struct rvx_library rvx_library __attribute__((used, section(".rvx.overlay"))) = {
    RVX_LIBRARY_MAGIC, rvx_library_exports, NULL, NULL, NULL};
