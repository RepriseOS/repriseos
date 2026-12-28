/* SPDX-License-Identifier: GPL-3.0-only */
#include "area.h"

/* ARM code: Thumb-1 has too few registers for these loops. */
#ifdef __arm__
#define FAST __attribute__((target("arm"), optimize("O2")))
#else
#define FAST
#endif

void area_init(struct area *a, uint16_t *out, uint32_t pitch, uint32_t side,
               uint32_t size)
{
    a->out = out;
    a->pitch = pitch;
    a->side = side;
    a->size = size;
    a->inverse = 0xffffffffu / (side * side) + 1;
    a->top = a->row = 0;
    for (uint32_t x = 0; x < size; x++)
        a->sums[x][0] = a->sums[x][1] = a->sums[x][2] = 0;
}

/* The source row across: line[x] holds the pixels it covers times their width in
 * 1/size, `side` in all. */
FAST static void across(struct area *a, const uint16_t *pixels)
{
    uint32_t side = a->side, size = a->size, red = 0, green = 0, blue = 0;
    uint32_t room = side; /* what the pixel of `line` still takes */
    uint16_t *line = a->line[0];
    for (const uint16_t *end = pixels + side; pixels < end; pixels++) {
        uint32_t pixel = *pixels, left = size;
        uint32_t r = pixel >> 11, g = pixel >> 5 & 63, b = pixel & 31;
        while (left >= room) {
            line[0] = (uint16_t)(red + r * room);
            line[1] = (uint16_t)(green + g * room);
            line[2] = (uint16_t)(blue + b * room);
            line += 3;
            left -= room;
            room = side;
            red = green = blue = 0;
        }
        red += r * left;
        green += g * left;
        blue += b * left;
        room -= left;
    }
}

FAST static uint32_t average(const struct area *a, uint32_t sum)
{
    return (uint32_t)((uint64_t)(sum + a->side * a->side / 2) * a->inverse >> 32);
}

FAST void area_row(struct area *a, const uint16_t *pixels)
{
    across(a, pixels);
    uint32_t bottom = a->top + a->size;
    while (a->top < bottom) {
        uint32_t edge = (a->row + 1) * a->side;
        uint32_t part = (bottom < edge ? bottom : edge) - a->top;
        uint32_t *sums = a->sums[0];
        const uint16_t *line = a->line[0];
        for (uint32_t i = a->size * 3; i; i--)
            *sums++ += *line++ * part;
        a->top += part;
        if (a->top < edge)
            break;
        uint16_t *out = a->out + a->row++ * a->pitch;
        sums = a->sums[0];
        for (uint32_t x = a->size; x; x--, sums += 3) {
            *out++ = (uint16_t)(average(a, sums[0]) << 11 | average(a, sums[1]) << 5 |
                                average(a, sums[2]));
            sums[0] = sums[1] = sums[2] = 0;
        }
    }
}
