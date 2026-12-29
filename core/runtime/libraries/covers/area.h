/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include <stdint.h>

enum { AREA_SIZE_MAX = 240, AREA_SIDE_MAX = 320 };

/* A square RGB565 picture of `side` pixels as one of `size` pixels. Each new pixel is
 * the average of the area it covers. The rows come from the top, in any portions. */
struct area {
    uint16_t *out;
    uint32_t pitch; /* pixels from row to row in `out` */
    uint32_t side, size;
    uint32_t inverse; /* 2^32 / side^2, rounded up */
    uint32_t top;     /* of the next source row, in 1/size of a source pixel */
    uint32_t row;     /* the next row of `out` */
    uint32_t sums[AREA_SIZE_MAX][3];
    uint16_t line[AREA_SIZE_MAX][3];
};

void area_init(struct area *a, uint16_t *out, uint32_t pitch, uint32_t side,
               uint32_t size);
void area_row(struct area *a, const uint16_t *pixels);
