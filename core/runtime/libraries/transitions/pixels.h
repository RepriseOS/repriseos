/* SPDX-License-Identifier: GPL-3.0-only */

/* What the drawn moves share. The files are ARM code for speed: include this after the
 * pragmas. A `weight` or a `light` is out of 256. */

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

/* Memory for one picture. The moves run one at a time on the UI task. */
struct line {
    const u32 *from; /* NULL: the backdrop */
    int step;        /* the pixels of `from` per pixel here, 65536 for one */
    int at;          /* along the line, for columns */
    int16_t index;   /* which line of `from` */
    uint16_t light;
    uint8_t paper; /* the weight of the color of paper */
};

extern union scratch {
    struct line lines[SCREEN_WIDTH];
    uint16_t share[SCREEN_WIDTH]; /* of the picture above, for each line */
    int16_t column[SCREEN_WIDTH];
} scratch;
#endif
