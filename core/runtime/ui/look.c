/* SPDX-License-Identifier: GPL-3.0-only */
/* The colour roles and the selection bar's shape for the pages extensions
 * draw (rv_ui_look_set): a theme's look and an interface's above it. */

#include "screen.h"
#include "osos-2.0.5.h"

/* Classic light's colours until an extension sets the colour roles, the same as
 * the Classic pack's in the extensions repository's themes/rvt/data/classic.toml.
 * Text, dim and paragraph are the colours Apple's labels, row details and text
 * pages pass to the draw. The highlight is the middle of Apple's gradient. The
 * selection colours are the ones Apple's selection bar is rendered from. Fill
 * and separator are white moved toward text by 28 and 46 of 255. The accent
 * wash is white moved toward Classic's accent fill #236cc5 by 40. */
static const u32 palette[RV_COLOR_ROLE_COUNT] = {
    [RV_COLOR_ROLE_BACKGROUND] = 0xffffffff,
    [RV_COLOR_ROLE_TEXT] = 0xff000000,
    [RV_COLOR_ROLE_HIGHLIGHT] = 0xff0084dc,
    [RV_COLOR_ROLE_HIGHLIGHT_TEXT] = 0xffffffff,
    [RV_COLOR_ROLE_DIM] = 0xff6d6d6d,
    [RV_COLOR_ROLE_PARAGRAPH] = 0xff474747,
    [RV_COLOR_ROLE_ACCENT_TEXT] = 0xff3185d0,
    [RV_COLOR_ROLE_SELECTION_TOP_LINE] = 0xff000000 | SelectionBarColor_TopLine,
    [RV_COLOR_ROLE_SELECTION_START] = 0xff000000 | SelectionBarColor_GradientStart,
    [RV_COLOR_ROLE_SELECTION_END] = 0xff000000 | SelectionBarColor_GradientEnd,
    [RV_COLOR_ROLE_SELECTION_BOTTOM_LINE] = 0xff000000 | SelectionBarColor_BottomLine,
    [RV_COLOR_ROLE_FILL] = 0xffe3e3e3,
    [RV_COLOR_ROLE_SEPARATOR] = 0xffd1d1d1,
    [RV_COLOR_ROLE_ACCENT_WASH] = 0xffdce8f6,
};

enum { THEME, INTERFACE, LAYERS };
static struct {
    const Pkg *owner; /* NULL with an all-zero look */
    struct rv_look look;
} looks[LAYERS];

int rvx_look(Pkg *p, const struct rv_look *l)
{
    if (l && (l->size < sizeof *l || l->reserved))
        return BAD_ARGUMENT;
    u32 layer = rvx_is_interface(p) ? INTERFACE : THEME;
    if (looks[layer].owner && looks[layer].owner != p)
        return ALREADY_BOUND;
    if (!l && !looks[layer].owner)
        return OK;
    looks[layer].owner = l ? p : NULL;
    looks[layer].look = l ? *l : (struct rv_look){0};
    rv_ui_redraw((rv_extension_handle)p);
    return OK;
}

void rvx_forget_look(Pkg *p)
{
    for (u32 i = 0; i < LAYERS; i++)
        if (looks[i].owner == p) {
            looks[i].owner = NULL;
            looks[i].look = (struct rv_look){0};
        }
}

void rvx_forget_colors(Pkg *p, const void *start, u32 bytes)
{
    for (u32 i = 0; i < LAYERS; i++)
        if (looks[i].owner == p &&
            (uintptr_t)looks[i].look.colors - (uintptr_t)start < bytes)
            looks[i].look.colors = NULL;
}

rv_color rvx_role_color(uint8_t role)
{
    const rv_color *from = looks[INTERFACE].look.colors;
    if (!from)
        from = looks[THEME].look.colors;
    return (from ? from
                 : palette)[role < RV_COLOR_ROLE_COUNT ? role : RV_COLOR_ROLE_TEXT];
}

void rv_ui_selection_shape(struct rv_selection_shape *out)
{
    const struct rv_look *l = &looks[looks[INTERFACE].owner ? INTERFACE : THEME].look;
    *out = (struct rv_selection_shape){.radius = l->radius,
                                       .margin = l->margin,
                                       .padding = rv_ui_selection_padding(l->radius)};
}
