/* SPDX-License-Identifier: GPL-3.0-only */
/* The moves of rv_transitions.h on canvases of several sizes: each writes every pixel of
 * the picture and none beside it, starts with the canvas below and ends with the one
 * above. */
#include <assert.h>
#include <string.h>
#pragma GCC diagnostic ignored "-Wunknown-pragmas"
#pragma GCC diagnostic ignored "-Wint-to-pointer-cast"
#pragma GCC diagnostic ignored "-Wpointer-to-int-cast"
#define _Static_assert(...)
#include "../../../core/apple/osos.h"
#include "../../../core/runtime/internal.h"
#undef _Static_assert
#define section(name) unused /* Mach-O names sections another way */
const struct rvx_library_export rvx_library_exports[1];
#include "../../../core/runtime/libraries/transitions/transitions.c"
#include "../../../core/runtime/libraries/transitions/turns.c"

rv_color rv_gfx_color(uint8_t role)
{
    return role == RV_COLOR_ROLE_BACKGROUND ? 0xffffffff : 0xff000000;
}

enum { STRIDE = 324, ROWS = 240, UNSET = 0x12345678 };

static u32 below[STRIDE * ROWS], above[STRIDE * ROWS], out[STRIDE * (ROWS + 2)];

static u32 at(const u32 *picture, int x, int y)
{
    return picture[y * STRIDE + x];
}

/* How far two colors are apart. */
static int apart(u32 a, u32 b)
{
    int most = 0;
    for (int shift = 0; shift < 24; shift += 8) {
        int d = (int)(a >> shift & 255) - (int)(b >> shift & 255);
        d = d < 0 ? -d : d;
        most = d > most ? d : most;
    }
    return most;
}

static void paint(void (*draw)(Frame), struct rv_move *move, int height, int top,
                  int progress)
{
    for (int i = 0; i < STRIDE * (ROWS + 2); i++)
        out[i] = UNSET;
    draw(&(struct rv_move_frame){.out = out + STRIDE,
                                 .below = below,
                                 .above = above,
                                 .width = 320,
                                 .height = height,
                                 .stride = STRIDE,
                                 .top = top,
                                 .progress = progress,
                                 .move = move});
    for (int y = -1; y <= ROWS; y++)
        for (int x = 0; x < STRIDE; x++) {
            u32 pixel = out[(y + 1) * STRIDE + x];
            if (y >= 0 && y < height && x < 320)
                assert(pixel >> 24 == 0xff);
            else
                assert(pixel == UNSET);
        }
}

int main(void)
{
    static void (*const moves[])(Frame) = {
        rv_move_card, rv_move_flip,         rv_move_cube,       rv_move_page_turn,
        rv_move_wipe, rv_move_blinds,       rv_move_cross_fade, rv_move_fade_through,
        rv_move_zoom, rv_move_zoom_through, rv_move_iris,       rv_move_dissolve};
    static const int heights[] = {240, 220, 196, 195, 1};
    for (int i = 0; i < STRIDE * ROWS; i++) {
        below[i] = 0xff000000 | (u32)(i / STRIDE) << 8 | (u32)(i % STRIDE & 255);
        above[i] = 0xff800000 | (u32)(i % STRIDE & 255) << 8 | (u32)(i / STRIDE);
    }
    for (unsigned m = 0; m < sizeof moves / sizeof *moves; m++)
        for (unsigned h = 0; h < sizeof heights / sizeof *heights; h++)
            for (uint8_t from = RV_EDGE_RIGHT; from <= RV_EDGE_TOP; from++) {
                struct rv_move move = {.from = from};
                int height = heights[h];
                for (int progress = 0; progress <= WHOLE; progress += 32)
                    paint(moves[m], &move, height, 0, progress);
                if (height == 1)
                    continue;
                /* The two ends, but for what one blend rounds off. */
                paint(moves[m], &move, height, 0, 0);
                for (int y = 0; y < height; y++)
                    for (int x = 0; x < 320; x++)
                        assert(apart(at(out + STRIDE, x, y), at(below, x, y)) <= 1);
                paint(moves[m], &move, height, 0, WHOLE);
                for (int y = 0; y < height; y++)
                    for (int x = 0; x < 320; x++)
                        assert(apart(at(out + STRIDE, x, y), at(above, x, y)) <= 1);
            }

    /* A wipe from the right has the canvas above there first, one from the left there. */
    struct rv_move right = {0}, left = {.from = RV_EDGE_LEFT};
    paint(rv_move_wipe, &right, 220, 0, WHOLE / 2);
    assert(at(out + STRIDE, 319, 9) == at(above, 319, 9) &&
           at(out + STRIDE, 0, 9) == at(below, 0, 9));
    paint(rv_move_wipe, &left, 220, 0, WHOLE / 2);
    assert(at(out + STRIDE, 319, 9) == at(below, 319, 9) &&
           at(out + STRIDE, 0, 9) == at(above, 0, 9));

    /* A zoom from a place counts from the top of the canvas. Any place is safe. */
    struct rv_move place = {.rect = {40, 60, 40, 30}};
    paint(rv_move_zoom, &place, 196, 20, 256);
    paint(rv_move_zoom, &place, 196, 20, 1);
    assert(at(out + STRIDE, 60, 39) == at(below, 60, 39)); /* row 59 of the canvas */
    paint(rv_move_zoom, &place, 196, 20, 255);
    assert(at(out + STRIDE, 60, 50) >> 16 & 0xff);
    place.rect = (struct rv_rect){-300, -300, 1000, 1000};
    for (int progress = 0; progress <= WHOLE; progress += 32)
        paint(rv_move_zoom, &place, 220, 0, progress);
    return 0;
}
