/* SPDX-License-Identifier: GPL-3.0-only */
/* The scaler of covers against the exact average of each area. */
#include "area.h"
#include <assert.h>
#include <math.h>
#include <stdlib.h>

enum { GUARD = 0x1234 };

static uint16_t in[AREA_SIDE_MAX * AREA_SIDE_MAX];
static uint16_t out[(AREA_SIZE_MAX + 1) * AREA_SIZE_MAX];
static struct area area;

static void scale(uint32_t side, uint32_t size, uint32_t pitch)
{
    for (uint32_t i = 0; i < pitch * size; i++)
        out[i] = GUARD;
    area_init(&area, out, pitch, side, size);
    for (uint32_t y = 0; y < side; y++)
        area_row(&area, in + y * side);
    assert(area.row == size);
}

static void channels(uint16_t pixel, double c[3])
{
    c[0] = pixel >> 11, c[1] = pixel >> 5 & 63, c[2] = pixel & 31;
}

static void exact(uint32_t side, uint32_t size, uint32_t x, uint32_t y, double sum[3])
{
    double step = (double)side / size;
    double left = x * step, right = left + step, top = y * step, bottom = top + step;
    sum[0] = sum[1] = sum[2] = 0;
    for (uint32_t v = (uint32_t)top; v < side && v < bottom; v++)
        for (uint32_t u = (uint32_t)left; u < side && u < right; u++) {
            double c[3], part = (fmin(right, u + 1) - fmax(left, u)) *
                                (fmin(bottom, v + 1) - fmax(top, v));
            if (part <= 0)
                continue;
            channels(in[v * side + u], c);
            for (int i = 0; i < 3; i++)
                sum[i] += c[i] * part / (step * step);
        }
}

int main(void)
{
    static const uint32_t sides[] = {55, 128, 320};
    for (int s = 0; s < 3; s++) {
        uint32_t side = sides[s];
        for (uint32_t size = 1; size <= AREA_SIZE_MAX; size++) {
            uint32_t pitch = (size + 1) & ~1u;
            for (uint32_t i = 0; i < side * side; i++)
                in[i] = 0xffff;
            scale(side, size, pitch);
            for (uint32_t y = 0; y < size; y++) {
                for (uint32_t x = 0; x < size; x++)
                    assert(out[y * pitch + x] == 0xffff);
                assert(pitch == size || out[y * pitch + size] == GUARD);
            }
            for (uint32_t i = 0; i < side * side; i++)
                in[i] = (uint16_t)rand();
            scale(side, size, pitch);
            for (int n = 0; n < 40; n++) {
                uint32_t x = (uint32_t)rand() % size, y = (uint32_t)rand() % size;
                double want[3], got[3];
                exact(side, size, x, y, want);
                channels(out[y * pitch + x], got);
                for (int i = 0; i < 3; i++)
                    assert(fabs(got[i] - want[i]) <= 0.502);
            }
            for (uint32_t i = 0; side == size && i < side * side; i++)
                assert(out[i / side * pitch + i % side] == in[i]);
        }
    }
    return 0;
}
