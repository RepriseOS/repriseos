/* SPDX-License-Identifier: GPL-3.0-only */

/* The drawn moves that turn a picture. Each works on lines: columns for a move from the
 * left or the right, rows for one from the top or the bottom. Line 0 is the one farthest
 * from the edge the move comes from. A line of the display shows one line of a picture,
 * nearer or farther, so one division per line is enough. */

#pragma GCC optimize("O2")
#ifdef __arm__
#pragma GCC target("arm")
#endif
#include "pixels.h"

enum {
    EYE = 640, /* pixels from the eye to the display */
    ONE = 65536,
    PAPER = 0xe8e8e8,
};

#define LINES scratch.lines

/* The color at `v` along line `l` of `limit`, where `next` is the way to the following
 * pixel. A pixel on the edge has its share of the backdrop. */
static u32 edge(const struct line *l, int v, int limit, int next)
{
    int step = l->half * 2, share = v < 0 ? v + step : limit - v;
    if (share <= 0)
        return BACKDROP;
    u32 c = darker(l->from[v < 0 ? 0 : (v >> 16) * next], l->light);
    if (v >= 0 && share >= step)
        return c;
    return blend(BACKDROP, c, share >= ONE ? 255 : (u32)share >> 8);
}

/* The color at `v` between `c` and the pixel after it. */
static inline u32 between(u32 c, u32 after, int v, u32 light)
{
    u32 rest = ((u32)v >> 8 & 0xff) * light >> 8;
    return sum(c, light - rest, after, rest);
}

/* Where line `l` starts, for a picture of `width` in the middle. */
static inline int start(const struct line *l, int width)
{
    return (width << 15) - width * l->half;
}

static void draw_rows(Frame f)
{
    int width = f->width, limit = width << 16, inside = limit - ONE;
    for (int y = 0; y < f->height; y++) {
        const struct line *l = &LINES[y];
        const u32 *from = l->from;
        u32 *out = f->out + y * f->stride;
        if (!from) {
            fill(out, BACKDROP, width);
            continue;
        }
        int v = start(l, width), step = l->half * 2;
        u32 light = l->light;
        u32 last = 0, made = 0xff000000;
        for (int x = 0; x < width; x++, v += step) {
            if ((u32)v >= (u32)inside) {
                out[x] = edge(l, v, limit, 1);
                continue;
            }
            const u32 *in = from + (v >> 16);
            u32 c = in[0], after = in[1];
            if (c != after) {
                ONLY_WHEN_NEW();
                out[x] = between(c, after, v, light);
                continue;
            }
            if (c != last) {
                ONLY_WHEN_NEW();
                last = c;
                made = darker(c, light);
            }
            out[x] = made;
        }
    }
}

static void draw_columns(Frame f)
{
    int count = f->width, stride = f->stride, limit = f->height << 16,
        inside = limit - ONE;
    for (int x = 0; x < count; x++)
        if (LINES[x].from)
            LINES[x].at = start(&LINES[x], f->height);
    for (int y = 0; y < f->height; y++) {
        u32 *out = f->out + y * stride;
        struct line *l = LINES;
        for (int x = 0; x < count; x++, l++) {
            const u32 *in = l->from;
            if (!in) {
                out[x] = BACKDROP;
                continue;
            }
            int v = l->at;
            l->at = v + l->half * 2;
            if ((u32)v >= (u32)inside) {
                out[x] = edge(l, v, limit, stride);
                continue;
            }
            in += (v >> 16) * stride;
            u32 c = in[0], after = in[stride];
            if (c == after) {
                ONLY_WHEN_NEW();
                out[x] = darker(c, l->light);
            } else {
                ONLY_WHEN_NEW();
                out[x] = between(c, after, v, l->light);
            }
        }
    }
}

static void draw_lines(Frame f)
{
    if (upright(f))
        draw_rows(f);
    else
        draw_columns(f);
}

/* The fold runs away from the edge. Behind it lies the back of the page. */
void rv_move_page_turn(Frame f)
{
    int count = length(f), last = count - 1, fold = count - (count * f->progress >> 10);
    int back = (count - fold) / 2, flap = within(fold - back, 0, fold);
    int turn = mirrored(f), rows = upright(f), way = turn ? -1 : 1;
    /* Both shadows end before these. */
    int plain = within(flap - SHADOW, 0, flap), bare = within(fold + SHADOW, 0, count);
    uint16_t *share = scratch.share;
    for (int i = plain; i < bare; i++)
        share[i] = (uint16_t)(i < flap   ? shadow(fold - back - i, back)
                              : i < fold ? (u32)(150 + (fold - i) * 80 / (back + 1))
                                         : shadow(i - fold, fold));
    for (int y = 0; y < f->height; y++) {
        const u32 *below = f->below + y * f->stride, *above = f->above + y * f->stride;
        u32 *out = f->out + y * f->stride;
        if (rows) {
            int i = turn ? last - y : y;
            if (i >= flap && i < fold) {
                int from = within(2 * fold - i, 0, last);
                tint(out, f->below + (turn ? last - from : from) * f->stride, f->width,
                     PAPER, share[i]);
            } else {
                shade(out, i < fold ? below : above, f->width,
                      i < plain || i >= bare ? OPAQUE : share[i]);
            }
            continue;
        }
        copy(out + (turn ? count - plain : 0), below + (turn ? count - plain : 0),
             plain);
        copy(out + (turn ? 0 : bare), above + (turn ? 0 : bare), count - bare);
        if (turn) {
            out += last;
            below += last;
            above += last;
        }
        int i = plain;
        for (; i < flap; i++)
            out[i * way] = darker(below[i * way], share[i]);
        for (; i < fold; i++) {
            int from = 2 * fold - i;
            out[i * way] =
                blend(below[(from > last ? last : from) * way], PAPER, share[i]);
        }
        for (; i < bare; i++)
            out[i * way] = darker(above[i * way], share[i]);
    }
}

/* From here on the code runs once per line: Thumb, for size. */
#ifdef __arm__
#pragma GCC target("thumb")
#endif

/* Sine and cosine, 4096 for 1. WHOLE is half a turn. */
static int sine(int a)
{
    int sign = 1;
    a &= 2 * WHOLE - 1;
    if (a >= WHOLE) {
        a -= WHOLE;
        sign = -1;
    }
    int p = a * (WHOLE - a) >> 6;
    return sign * (p * (3174 + (922 * p >> 12)) >> 12);
}

static int cosine(int a)
{
    return sine(a + WHOLE / 2);
}

/* Line `i` shows the line of `from` `at` sixteenths of a pixel from the middle. The middle
 * is `depth` behind the display and each pixel from it `slope` more, in 1/4096. Nothing
 * when the line is off the picture. */
static int turned(Frame f, int i, const u32 *from, int at, int depth, int slope,
                  int light)
{
    int count = length(f), half = count * 8, index = (at + half) >> 4;
    int inside = at >= -half && at < half;
    if (mirrored(f)) {
        i = count - 1 - i;
        index = count - 1 - index;
    }
    struct line *l = &LINES[i];
    l->from = NULL;
    if (!inside)
        return 0;
    l->from = from + index * (upright(f) ? f->stride : 1);
    l->half = (uint16_t)(((EYE << 12) + depth + at * slope / 16) / EYE * 8);
    l->light = (uint16_t)light;
    return 1;
}

/* A side of a card or a cube is a line in the plane of the eye. The ray through the
 * display `x` from the middle meets it at n / d. NOWHERE is off every picture. */
enum { NOWHERE = 1 << 20 };

static int meets(int n, int d)
{
    return d > 3 ? n * 4 / (d >> 2) : NOWHERE;
}

void rv_move_flip(Frame f)
{
    int angle = f->progress, count = length(f);
    const u32 *from = f->below;
    if (angle >= WHOLE / 2) {
        from = f->above;
        angle -= WHOLE;
    }
    int c = cosine(angle), s = sine(angle);
    for (int i = 0; i < count; i++) {
        int x = i - count / 2, d = (c * EYE - x * s) >> 12,
            at = d > 0 ? x * EYE * 16 / d : NOWHERE;
        turned(f, i, from, at, 0, s, OPAQUE - 80 + (c * 80 >> 12));
    }
    draw_lines(f);
}

void rv_move_cube(Frame f)
{
    int angle = f->progress / 2, count = length(f), half = count / 2;
    int c = cosine(angle), s = sine(angle);
    /* How far the middle of each side is behind the display. */
    int below = half * (4096 - c), above = half * (4096 - s);
    for (int i = 0; i < count; i++) {
        int x = i - half;
        int at = meets(x * ((EYE * 4096 + below) >> 6) + ((half * s) >> 6) * EYE,
                       (c * EYE + x * s) >> 6);
        if (turned(f, i, f->below, at, below, -s, OPAQUE - (s * 80 >> 12)))
            continue;
        at = meets(x * ((EYE * 4096 + above) >> 6) - ((half * c) >> 6) * EYE,
                   (s * EYE - x * c) >> 6);
        turned(f, i, f->above, at, above, c, OPAQUE - (c * 80 >> 12));
    }
    draw_lines(f);
}
