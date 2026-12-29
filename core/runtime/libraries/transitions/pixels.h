/* SPDX-License-Identifier: GPL-3.0-only */

/* What the drawn moves share. The loops over pixels are ARM code for speed: include
 * this after the pragmas. A `weight` or a `light` is out of 256. */

#ifndef TRANSITIONS_PIXELS_H
#define TRANSITIONS_PIXELS_H
#include "runtime/internal.h"
#include "rv_transitions.h"

typedef const struct rv_move_frame *Frame;

enum { WHOLE = 1024, OPAQUE = 256, SCREEN_WIDTH = 320 };

#define BACKDROP 0xff101014u /* behind a card or a cube */

/* `weight` of `to`. */
static inline u32 blend(u32 from, u32 to, u32 weight)
{
    u32 rb = from & 0xff00ff, g = from & 0xff00;
    rb += (((to & 0xff00ff) - rb) * weight) >> 8;
    g += (((to & 0xff00) - g) * weight) >> 8;
    return 0xff000000 | (rb & 0xff00ff) | (g & 0xff00);
}

static inline u32 darker(u32 c, u32 light)
{
    return 0xff000000 | (((c & 0xff00ff) * light >> 8) & 0xff00ff) |
           (((c & 0xff00) * light >> 8) & 0xff00);
}

/* `one` and `other`, each with its weight. Both weights are OPAQUE at most together. */
static inline u32 sum(u32 one, u32 weight, u32 other, u32 rest)
{
    u32 rb = (one & 0xff00ff) * weight + (other & 0xff00ff) * rest,
        g = (one & 0xff00) * weight + (other & 0xff00) * rest;
    return 0xff000000 | (rb >> 8 & 0xff00ff) | (g >> 8 & 0xff00);
}

/* The light `distance` pixels from an edge that lies higher: the shadow is weak at the edge
 * and runs out softly. It comes and goes with the edge, of which `there` pixels are on the
 * screen. */
enum { SHADOW = 28 };

static inline u32 shadow(int distance, int there)
{
    int left = (there < SHADOW ? there : SHADOW) - distance;
    return left <= 0 ? OPAQUE : (u32)(OPAQUE - left * left * 64 / (SHADOW * SHADOW));
}

/* The light on a canvas that lies `progress` far below another. */
static inline u32 dimmed(int progress)
{
    return OPAQUE - ((u32)progress * 72 >> 10);
}

static inline int within(int value, int low, int high)
{
    return value < low ? low : value > high ? high : value;
}

static inline int upright(Frame f)
{
    return f->move->from == RV_EDGE_BOTTOM || f->move->from == RV_EDGE_TOP;
}

/* From the left or the top. */
static inline int mirrored(Frame f)
{
    return f->move->from == RV_EDGE_LEFT || f->move->from == RV_EDGE_TOP;
}

static inline int length(Frame f)
{
    return upright(f) ? f->height : f->width;
}

static inline void copy(u32 *out, const u32 *in, int pixels)
{
    if (pixels > 0)
        __builtin_memcpy(out, in, (u32)pixels * 4);
}

static inline void fill(u32 *out, u32 color, int pixels)
{
    for (int x = 0; x < pixels; x++)
        out[x] = color;
}

/* Most pixels of a screen repeat the one before, and their color is there already. The
 * compiler would work it out for each pixel and then drop it: it moves nothing ahead of
 * this. */
#define ONLY_WHEN_NEW() __asm__ volatile("")

static inline void shade(u32 *out, const u32 *in, int pixels, u32 light)
{
    if (light >= OPAQUE) {
        copy(out, in, pixels);
        return;
    }
    u32 last = 0, made = 0xff000000;
    for (int x = 0; x < pixels; x++) {
        u32 c = in[x];
        if (c != last) {
            ONLY_WHEN_NEW();
            last = c;
            made = darker(c, light);
        }
        out[x] = made;
    }
}

static inline void tint(u32 *out, const u32 *in, int pixels, u32 color, u32 weight)
{
    u32 last = color, made = color | 0xff000000;
    for (int x = 0; x < pixels; x++) {
        u32 c = in[x];
        if (c != last) {
            ONLY_WHEN_NEW();
            last = c;
            made = blend(c, color, weight);
        }
        out[x] = made;
    }
}

/* Memory for one picture. The moves run one at a time on the UI task. */
struct line {
    const u32 *from;      /* the first pixel of a line, NULL: the backdrop */
    int at;               /* along the line, for columns */
    uint16_t half, light; /* half the pixels of `from` per pixel here, 32768 for one */
};

extern union scratch {
    struct line lines[SCREEN_WIDTH];
    uint16_t share[SCREEN_WIDTH]; /* a weight or a light for each line */
    uint16_t column[SCREEN_WIDTH][2];
} scratch;
#endif
