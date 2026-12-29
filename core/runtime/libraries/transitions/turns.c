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

static inline u32 lit(u32 c, const struct line *l)
{
    if (l->paper)
        c = blend(c, PAPER, l->paper);
    return l->light >= OPAQUE ? c : darker(c, l->light);
}

/* The color at `v` along line `l` of `limit`, where `first` is its first pixel and `next`
 * the way to the following one. A pixel on the edge has its share of the backdrop. */
static inline u32 sample(const struct line *l, const u32 *first, int v, int limit,
                         int next)
{
    if (v < 0 || v >= limit) {
        int over = v + l->step;
        if (v >= 0 || over <= 0)
            return BACKDROP;
        return blend(BACKDROP, lit(*first, l), over >= ONE ? 255 : (u32)over >> 8);
    }
    const u32 *in = first + (v >> 16) * next;
    u32 c = *in;
    if (v < limit - ONE)
        c = blend(c, in[next], (u32)(v >> 8) & 0xff);
    c = lit(c, l);
    int left = limit - v;
    return left >= l->step ? c : blend(BACKDROP, c, left >= ONE ? 255 : (u32)left >> 8);
}

/* Where line `l` starts, for a picture of `width` in the middle. */
static inline int start(const struct line *l, int width)
{
    return (width << 15) - width * (l->step >> 1);
}

static void draw_rows(Frame f)
{
    int width = f->width;
    for (int y = 0; y < f->height; y++) {
        const struct line *l = &LINES[y];
        u32 *out = f->out + y * f->stride;
        if (!l->from) {
            for (int x = 0; x < width; x++)
                out[x] = BACKDROP;
            continue;
        }
        const u32 *in = l->from + l->index * f->stride;
        if (l->step == ONE && l->light >= OPAQUE && !l->paper) {
            __builtin_memcpy(out, in, (u32)width * 4);
        } else {
            int v = start(l, width);
            for (int x = 0; x < width; x++, v += l->step)
                out[x] = sample(l, in, v, width << 16, 1);
        }
    }
}

static void draw_columns(Frame f)
{
    int count = f->width, limit = f->height << 16;
    for (int x = 0; x < count; x++)
        LINES[x].at = start(&LINES[x], f->height);
    for (int y = 0; y < f->height; y++) {
        u32 *out = f->out + y * f->stride;
        for (int x = 0; x < count; x++) {
            struct line *l = &LINES[x];
            out[x] = l->from ? sample(l, l->from + l->index, l->at, limit, f->stride)
                             : BACKDROP;
            l->at += l->step;
        }
    }
}

static void draw_lines(Frame f)
{
    int last = length(f) - 1;
    if (mirrored(f))
        for (int a = 0, b = last; a <= b; a++, b--) {
            struct line one = LINES[a], other = LINES[b];
            one.index = (int16_t)(last - one.index);
            other.index = (int16_t)(last - other.index);
            LINES[a] = other;
            LINES[b] = one;
        }
    if (upright(f))
        draw_rows(f);
    else
        draw_columns(f);
}

/* Line `i` shows the line of `from` `at` sixteenths of a pixel from the middle. The middle
 * is `depth` behind the display and each pixel from it `slope` more, in 1/4096. Nothing
 * when the line is off the picture. */
static int turned(int i, const u32 *from, int at, int count, int depth, int slope,
                  int light)
{
    int half = count * 8;
    if (at < -half || at >= half)
        return 0;
    LINES[i] = (struct line){
        .from = from,
        .step = ((EYE << 12) + depth + at * slope / 16) / EYE * 16,
        .index = (int16_t)((at + half) >> 4),
        .light = (uint16_t)light,
    };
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
        if (!turned(i, from, at, count, 0, s, OPAQUE - 80 + (c * 80 >> 12)))
            LINES[i].from = NULL;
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
        if (turned(i, f->below, at, count, below, -s, OPAQUE - (s * 80 >> 12)))
            continue;
        at = meets(x * ((EYE * 4096 + above) >> 6) - ((half * c) >> 6) * EYE,
                   (s * EYE - x * c) >> 6);
        if (!turned(i, f->above, at, count, above, c, OPAQUE - (c * 80 >> 12)))
            LINES[i].from = NULL;
    }
    draw_lines(f);
}

static void flat(int i, const u32 *from, int index, int light, int paper)
{
    LINES[i] = (struct line){.from = from,
                             .step = ONE,
                             .index = (int16_t)index,
                             .light = (uint16_t)light,
                             .paper = (uint8_t)paper};
}

/* The fold runs away from the edge. Behind it lies the back of the page. */
void rv_move_page_turn(Frame f)
{
    int count = length(f), fold = count - (count * f->progress >> 10);
    int back = (count - fold) / 2;
    for (int i = 0; i < count; i++) {
        int bare = i - fold, flap = fold - back - i;
        if (bare >= 0)
            flat(i, f->above, i, (int)shadow(bare, fold), 0);
        else if (flap <= 0)
            flat(i, f->below, within(2 * fold - i, 0, count - 1), OPAQUE,
                 150 - bare * 80 / (back + 1));
        else
            flat(i, f->below, i, (int)shadow(flap, back), 0);
    }
    draw_lines(f);
}
