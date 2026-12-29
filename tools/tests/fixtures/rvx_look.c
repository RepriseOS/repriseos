/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define _Static_assert(...)
#include "../../../core/runtime/ui/screen.h"
#undef _Static_assert

static Pkg theme, other_theme, interface, other_interface;
static unsigned redraws;

int rvx_is_interface(const Pkg *p)
{
    return p == &interface || p == &other_interface;
}

void rv_ui_redraw(rv_extension_handle self)
{
    (void)self;
    redraws++;
}

#include "../../../core/runtime/ui/look.c"

static rv_color dark[RV_COLOR_ROLE_COUNT], blue[RV_COLOR_ROLE_COUNT];
static const struct rv_look rounded = {
    .size = sizeof rounded, .colors = dark, .radius = 11, .margin = 4};
static const struct rv_look square = {.size = sizeof square, .colors = blue};
static const struct rv_look shape_only = {
    .size = sizeof shape_only, .radius = 8, .margin = 2};

static int shows(rv_color text, unsigned radius, unsigned margin, unsigned padding)
{
    struct rv_selection_shape s;
    rv_ui_selection_shape(&s);
    return rvx_role_color(RV_COLOR_ROLE_TEXT) == text && s.radius == radius &&
           s.margin == margin && s.padding == padding && !s.reserved;
}

int main(void)
{
    const rv_color stock = rvx_role_color(RV_COLOR_ROLE_TEXT);
    dark[RV_COLOR_ROLE_TEXT] = 0xffeeeeee;
    blue[RV_COLOR_ROLE_TEXT] = 0xff0000ff;
    assert(shows(stock, 0, 0, 0) && rvx_role_color(200) == stock);

    /* Both orders end the same, with the interface's square bar. */
    for (int order = 0; order < 2; order++) {
        assert(rvx_look(order ? &interface : &theme, order ? &square : &rounded) == OK);
        assert(order ? shows(0xff0000ff, 0, 0, 0) : shows(0xffeeeeee, 11, 4, 3));
        assert(rvx_look(order ? &theme : &interface, order ? &rounded : &square) == OK);
        assert(shows(0xff0000ff, 0, 0, 0));
        /* One of each sort. */
        assert(rvx_look(&other_theme, &rounded) == ALREADY_BOUND);
        assert(rvx_look(&other_interface, &rounded) == ALREADY_BOUND);
        assert(rvx_look(&other_theme, NULL) == ALREADY_BOUND);
        assert(shows(0xff0000ff, 0, 0, 0));
        /* The theme goes on below and shows as it is by then. */
        assert(rvx_look(&theme, &shape_only) == OK && shows(0xff0000ff, 0, 0, 0));
        assert(rvx_look(&interface, NULL) == OK && shows(stock, 8, 2, 1));
        assert(rvx_look(&theme, NULL) == OK && shows(stock, 0, 0, 0));
    }

    /* An interface without colours keeps the theme's, with its own shape. */
    assert(rvx_look(&theme, &rounded) == OK && rvx_look(&interface, &shape_only) == OK);
    assert(shows(0xffeeeeee, 8, 2, 1));

    /* The block that holds the colours goes, on one layer alone. */
    assert(rvx_look(&interface, &square) == OK);
    rvx_forget_colors(&theme, blue, sizeof blue);
    rvx_forget_colors(&interface, dark, sizeof dark);
    assert(shows(0xff0000ff, 0, 0, 0));
    rvx_forget_colors(&interface, blue, sizeof blue);
    assert(shows(0xffeeeeee, 0, 0, 0));
    rvx_forget_look(&interface);
    assert(shows(0xffeeeeee, 11, 4, 3) && rvx_look(&other_interface, NULL) == OK);
    rvx_forget_look(&theme);
    assert(shows(stock, 0, 0, 0));

    /* What is refused changes nothing. Nothing given up, nothing drawn again. */
    unsigned before = redraws;
    struct rv_look bad = rounded;
    bad.size = 4;
    assert(rvx_look(&theme, &bad) == BAD_ARGUMENT);
    bad = rounded;
    bad.reserved = 1;
    assert(rvx_look(&theme, &bad) == BAD_ARGUMENT);
    assert(rvx_look(&theme, NULL) == OK && redraws == before && shows(stock, 0, 0, 0));
    puts("PASS: looks of a theme and an interface");
    return 0;
}
