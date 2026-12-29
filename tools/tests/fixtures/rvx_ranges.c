/* SPDX-License-Identifier: GPL-3.0-only */
/* The numbers, slider positions and texts of ranges. */
#include <assert.h>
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
#include "../../../core/resident/patch.h"
#undef PATCH_ARM
#define PATCH_ARM
#include "../../../core/runtime/internal.h"
#undef _Static_assert
/* The build generates the text ids. */
enum { RV_TEXT_on = 4, RV_TEXT_off };
#include "../../../core/runtime/ui/setting_values.c"

static const uint16_t labels[] = {1, 2, 3};
static const char *named(const struct context *ctx, int32_t value)
{
    (void)ctx;
    return value == -12 ? "lowest" : NULL;
}
static const struct rvx_setting settings[] = {
    {.key = 1, .type = RV_SETTING_TYPE_INT, .minimum = -12, .maximum = 13, .step = 10,
     .label_text = named},
    {.key = 2, .type = RV_SETTING_TYPE_INT, .labels = labels, .label_count = 3},
    {.key = 3, .type = RV_SETTING_TYPE_INT, .minimum = INT32_MIN, .maximum = INT32_MAX,
     .step = 2048},
    {.key = 4, .type = RV_SETTING_TYPE_INT, .maximum = 1},
};
static int32_t stored;
const struct rvx_setting *rvx_declaration(Pkg *p, uint16_t key)
{
    (void)p;
    return key && key <= 4 ? settings + key - 1 : NULL;
}
int32_t rvx_get_int(Pkg *p, uint16_t key) { (void)p, (void)key; return stored; }
const char *rvx_text(const Pkg *p, uint16_t id) { (void)p; return id < 4 ? "label" : id == RV_TEXT_on ? "on" : "off"; }

int rvx_set_int(Pkg *p, uint16_t key, int32_t n) { (void)p, (void)key; stored = n; return OK; }

static void slides(uint16_t key, int32_t from, int steps, int32_t to)
{
    struct screen page = {.kind = RV_SCREEN_KIND_SLIDER, .choice.key = key};
    struct frame f = {.screen = &page};
    stored = from;
    assert(rvx_slide(&f, steps) == (from != to) && stored == to);
}

static void shows(uint16_t key, int32_t value, u32 position, const char *text)
{
    stored = value;
    assert(rvx_shown_position(NULL, rvx_declaration(NULL, key)) == position);
    assert(!strcmp(rvx_setting_label(NULL, key), text));
    assert(!strcmp(rvx_setting_caption(NULL, key), text));
}

int main(void)
{
    /* -12, -2, 8 and the shorter step to 13. */
    const struct rvx_setting *s = settings;
    assert(rvx_positions(s) == 4);
    assert(rvx_position_value(s, 0) == -12 && rvx_position_value(s, 2) == 8);
    assert(rvx_position_value(s, 3) == 13);
    shows(1, -2, 1, "-2");
    shows(1, 5, 1, "5");
    shows(1, 13, 3, "13");
    shows(1, 900, 3, "13");
    stored = -900;
    assert(rvx_shown_value(NULL, 1) == -12 && rvx_shown_position(NULL, s) == 0);
    assert(!strcmp(rvx_value_text(NULL, s, 0, 0), "0"));

    slides(1, -12, 1, -2);
    slides(1, 8, 1, 13);
    slides(1, 13, 1, 13);
    slides(1, 13, -1, 8);
    slides(1, -12, -1, -12);
    slides(1, 5, -1, -2);
    slides(1, 5, 1, 8);
    slides(1, 5, -9, -12);
    slides(1, 5, 9, 13);
    slides(1, 13, -9, -12);
    slides(2, 1, 1, 2);
    slides(2, 2, 1, 2);
    slides(2, 0, -3, 0);
    slides(4, 0, 1, 0);

    shows(2, 2, 2, "label");
    shows(3, INT32_MIN, 0, "-2147483648");
    shows(3, INT32_MAX, rvx_positions(settings + 2) - 1, "2147483647");
    assert(!rvx_is_range(&(struct rvx_setting){.type = RV_SETTING_TYPE_INT, .minimum = INT32_MIN,
                                               .maximum = INT32_MAX, .step = 1}));
    shows(4, 1, 0, "on");
    shows(4, 0, 0, "off");
    assert(!rvx_positions(settings + 3) && !rvx_positions(NULL));
    assert(!rvx_shown_position(NULL, NULL));
    return 0;
}
