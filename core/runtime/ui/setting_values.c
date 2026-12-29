/* SPDX-License-Identifier: GPL-3.0-only */
/* The values of settings as rows, panes and sliders show them. */

#include "runtime/ui/native/native_ui.h"
#include "pages.h"
#include "rv_interface.h"

int rvx_value_shown(Pkg *p, const struct rvx_setting *s, int32_t value)
{
    if (!s || !s->available)
        return 1;
    struct context ctx = {.self = p, .row = -1};
    return s->available(&ctx, value) != 0;
}

int rvx_is_range(const struct rvx_setting *s)
{
    return s && s->type == RV_SETTING_TYPE_INT && s->step && s->maximum >= s->minimum &&
           ((u32)s->maximum - (u32)s->minimum) / s->step < RV_PAGE_BAR_MAX;
}

/* The last step of a range can be a shorter one, onto the maximum. */
u32 rvx_positions(const struct rvx_setting *s)
{
    if (!rvx_is_range(s))
        return s && s->labels ? s->label_count : 0;
    u32 span = (u32)s->maximum - (u32)s->minimum;
    return span / s->step + (span % s->step != 0) + 1;
}

int32_t rvx_position_value(const struct rvx_setting *s, u32 position)
{
    if (!rvx_is_range(s))
        return (int32_t)position;
    return position + 1 >= rvx_positions(s)
               ? s->maximum
               : (int32_t)((u32)s->minimum + position * s->step);
}

u32 rvx_shown_position(Pkg *p, const struct rvx_setting *s)
{
    if (!s)
        return 0;
    int32_t value = rvx_shown_value(p, s->key);
    if (rvx_is_range(s))
        return value == s->maximum ? rvx_positions(s) - 1
                                   : ((u32)value - (u32)s->minimum) / s->step;
    return (u32)value < rvx_positions(s) ? (u32)value : 0;
}

int32_t rvx_shown_value(Pkg *p, uint16_t key)
{
    const struct rvx_setting *s = rvx_declaration(p, key);
    int32_t v = rvx_get_int(p, key);
    if (rvx_is_range(s))
        return v < s->minimum ? s->minimum : v > s->maximum ? s->maximum : v;
    if (!s || !s->labels || !s->label_count || s->screen == RV_SCREEN_KIND_MULTI_CHOICE)
        return v;
    if ((u32)v >= s->label_count)
        v = s->fallback;
    if (s->screen == RV_SCREEN_KIND_SLIDER || rvx_value_shown(p, s, v))
        return v;
    if (rvx_value_shown(p, s, s->fallback))
        return s->fallback;
    for (u32 i = 0; i < s->label_count; i++)
        if (rvx_value_shown(p, s, (int32_t)i))
            return (int32_t)i;
    return v;
}

int rvx_slide(struct frame *f, int steps)
{
    const struct rvx_setting *s =
        rvx_declaration(f->ctx.self, rvx_page_of(f)->choice.key);
    u32 count = rvx_positions(s);
    if (!count || !steps)
        return 0;
    u32 at = rvx_shown_position(f->ctx.self, s);
    /* From a value between two steps the first step down goes to the lower one. */
    int between = rvx_shown_value(f->ctx.self, s->key) != rvx_position_value(s, at);
    u32 from = at + (steps < 0 && between), next = from + (u32)steps;
    if (steps < 0 && (u32)-steps > from)
        next = 0;
    else if (steps > 0 && (u32)steps > count - 1 - at)
        next = count - 1;
    if (next == at && !between)
        return 0;
    rvx_set_int(f->ctx.self, s->key, rvx_position_value(s, next));
    return 1;
}

/* A setting's value as text: the label of the value its rows show, with
 * `caption` its caption when the setting has one, the number of a range, On or
 * Off for another setting without labels, NULL for a multi-choice. */
static const char *value_text(Pkg *p, uint16_t key, int caption)
{
    const struct rvx_setting *s = rvx_declaration(p, key);
    if (rvx_is_range(s))
        return rvx_value_text(p, s, rvx_shown_value(p, key), caption);
    if (!s || !s->labels)
        return rvx_text(NULL, rvx_get_int(p, key) ? CORE_TEXT(on) : CORE_TEXT(off));
    if (s->screen == RV_SCREEN_KIND_MULTI_CHOICE)
        return NULL;
    int32_t n = rvx_shown_value(p, key);
    if ((u32)n >= s->label_count)
        return NULL;
    return rvx_value_text(p, s, n, caption);
}

static const char *number(int32_t value)
{
    static char text[12];
    char *at = text + sizeof text - 1;
    u32 left = value < 0 ? 0u - (u32)value : (u32)value;
    do
        *--at = (char)('0' + left % 10);
    while (left /= 10);
    if (value < 0)
        *--at = '-';
    return at;
}

const char *rvx_value_text(Pkg *p, const struct rvx_setting *s, int32_t value, int caption)
{
    const char *(*now)(const struct context *, int32_t) =
        caption ? s->caption_text : s->label_text;
    if (now) {
        struct context ctx = {.self = p, .row = -1};
        const char *text = now(&ctx, value);
        if (text)
            return text;
    }
    if (caption && rvx_is_range(s))
        return rvx_value_text(p, s, value, 0);
    if (rvx_is_range(s))
        return number(value);
    if (caption && s->captions && s->captions[value])
        return rvx_text(p, s->captions[value]);
    return rvx_text(p, s->labels[value]);
}

const char *rvx_setting_label(Pkg *p, uint16_t key)
{
    return value_text(p, key, 0);
}

const char *rvx_setting_caption(Pkg *p, uint16_t key)
{
    return value_text(p, key, 1);
}

/* A pane's caption: computed, static or the caption or label of its setting;
 * NULL for none. */
const char *rvx_pane_caption(const struct pane *pane, Pkg *p, const struct context *ctx)
{
    if (pane->text)
        return pane->text(ctx);
    if (pane->label)
        return rvx_text(p, pane->label);
    return pane->caption ? rvx_setting_caption(p, pane->caption) : NULL;
}
