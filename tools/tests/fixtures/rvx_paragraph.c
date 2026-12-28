/* SPDX-License-Identifier: GPL-3.0-only */
/* A paragraph breaks where a line measured as a whole says, also with kerning, and only
 * the lines inside the clip are drawn. */
#include <assert.h>
#include <stdlib.h>
#include <string.h>
/* The firmware's addresses fit 32 bits, the host's do not. */
#pragma GCC diagnostic ignored "-Wpragmas"
#pragma GCC diagnostic ignored "-Wunknown-warning-option"
#pragma GCC diagnostic ignored "-Wint-to-pointer-cast"
#pragma GCC diagnostic ignored "-Wint-to-void-pointer-cast"
#pragma GCC diagnostic ignored "-Wpointer-to-int-cast"
#pragma GCC diagnostic ignored "-Wvoid-pointer-to-int-cast"
#define _Static_assert(...)
#include "../../../core/apple/osos.h"
#define osos_font_construct(handle, name, size, bold)                                  \
    ((void)(name), (void)(size), (void)(bold))

static char lines[400][100];
static int count, pen, tops[400];
static unsigned measured; /* characters */

/* 3 to 9 pixels a character, and pairs with an "A" stand closer. */
static int wide(const char *s)
{
    int w = 0;
    for (; *s; s++) {
        measured++;
        w += *s == ' ' ? 4 : 3 + *s % 7;
        if (*s == 'A' && s[1])
            w--;
    }
    return w;
}

static void draw(const char *s)
{
    assert(count < 400);
    tops[count] = pen;
    strcpy(lines[count++], s);
}

#define osos_graphics_set_font(c, f) ((void)(f))
#define osos_graphics_text_width(c, s) wide(s)
#define osos_graphics_font_ascent(c) 9
#define osos_graphics_font_descent(c) 3
#define osos_graphics_set_pen(c, x, y) ((void)(x), pen = (y) - 9)
#define osos_graphics_set_color(c, rgb) ((void)(rgb))
#define osos_graphics_set_mode(c, m) ((void)0)
#define osos_graphics_draw_text(c, s) draw(s)
#include "../../../core/runtime/ui/graphics.c"
#undef _Static_assert

struct frame *rvx_drawing;
void rvx_want_glyphs(unsigned font, const char *text)
{
    (void)font, (void)text;
}

rv_color rvx_role_color(uint8_t role)
{
    return role;
}

const void *rvx_drawn_bitmap(const struct bitmap *bitmap, u32 *size)
{
    (void)bitmap, (void)size;
    return NULL;
}

u32 rvx_site_call(u32 id, u32 a, u32 b, u32 c)
{
    (void)id, (void)a, (void)b, (void)c;
    return 0;
}

static uint64_t context[GraphicsContext_bytes / 8 + 1];

static void clip_to(int from, int to)
{
    RV_FIELD(context, GraphicsContext_clip_top, int32_t) = from;
    RV_FIELD(context, GraphicsContext_clip_left, int32_t) = 0;
    RV_FIELD(context, GraphicsContext_clip_bottom, int32_t) = to;
    RV_FIELD(context, GraphicsContext_clip_right, int32_t) = 320;
}

static int put(int y, int width, const char *text, uint32_t most)
{
    count = 0;
    return rv_gfx_paragraph(0, y, width, RV_FONT_TEXT, 0, text, most);
}

static void test_breaks(void)
{
    enum { STEP = 12 + PARAGRAPH_SPACING };

    clip_to(0, 1000);
    assert(put(0, 200, "one\ntwo", 9) == 2 * STEP && count == 2);
    assert(!strcmp(lines[0], "one") && !strcmp(lines[1], "two"));
    assert(put(0, 200, "one\n\n two\n", 9) == 3 * STEP);
    assert(!strcmp(lines[0], "one") && !*lines[1] && !strcmp(lines[2], "two"));
    assert(put(0, 200, "\none", 9) == 2 * STEP && !strcmp(lines[count - 1], "one"));
    assert(put(0, 200, "one\ntwo\nthree", 2) == 2 * STEP && count == 2);
    assert(put(0, 200, "", 9) == 0 && !count);
    /* A word wider than the line, then a new line. */
    assert(put(0, 40, "abcdefghijklmnop\nq", 9) == count * STEP && count > 2);
    assert(!strcmp(lines[count - 1], "q"));
}

/* Every line fits, and the next word would not have. */
static void test_wrapping(void)
{
    static const char some[] = "AAAAabcdefghij";
    char text[1200], joined[1300];
    srand(7);
    clip_to(-20000, 20000);
    for (int round = 0; round < 400; round++) {
        int width = 90 + rand() % 210; /* no word is wider */
        size_t n = 0;
        while (n < sizeof text - 12) {
            for (int left = 1 + rand() % 9; left; left--)
                text[n++] = some[(size_t)rand() % (sizeof some - 1)];
            text[n++] = ' ';
        }
        text[n - 1] = 0;
        put(0, width, text, 1000);
        *joined = 0;
        for (int i = 0; i < count; i++) {
            assert(wide(lines[i]) <= width);
            if (i)
                strcat(joined, " ");
            strcat(joined, lines[i]);
            if (i + 1 < count) {
                char more[200];
                strcpy(more, lines[i]);
                strcat(more, " ");
                strncat(more, lines[i + 1], strcspn(lines[i + 1], " "));
                assert(wide(more) > width || strlen(more) >= 95);
            }
        }
        assert(!strcmp(joined, text));
    }
}

static void test_clip(void)
{
    char text[2000] = "";
    for (int i = 0; i < 190; i++)
        strcat(text, "word word ");
    clip_to(0, 4000);
    int end = put(-300, 200, text, 1000), all = count;
    clip_to(30, 90);
    measured = 0;
    assert(put(-300, 200, text, 1000) == end);
    assert(count && count < 8 && all > 30);
    assert(tops[0] <= 30 && tops[count - 1] <= 90 && tops[count - 1] + 14 + 12 > 90);
    assert(measured < 5 * strlen(text)); /* and not each line again for every word */
}

int main(void)
{
    static const int32_t bounds[4] = {0, 0, 20000, 320};
    rvx_begin_draw(context, bounds);
    test_breaks();
    test_wrapping();
    test_clip();
    return 0;
}
