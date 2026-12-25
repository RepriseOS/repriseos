/* SPDX-License-Identifier: GPL-3.0-only */
/* The values of settings as rows, panes and sliders show them. */

#include "runtime/ui/native/native_ui.h"

int rvx_value_shown(Pkg *p, const struct rvx_setting *s, u32 value)
{
    if (!s || !s->available)
        return 1;
    struct context ctx = {p, NULL, NULL, NULL, -1, NULL};
    return s->available(&ctx, value) != 0;
}

int32_t rvx_shown_value(Pkg *p, uint16_t key)
{
    const struct rvx_setting *s = rvx_declaration(p, key);
    int32_t v = rvx_get_int(p, key);
    if (!s || !s->labels || !s->label_count || s->screen == RV_SCREEN_KIND_MULTI_CHOICE)
        return v;
    if ((u32)v >= s->label_count)
        v = s->fallback;
    if (s->screen == RV_SCREEN_KIND_SLIDER || rvx_value_shown(p, s, (u32)v))
        return v;
    if (rvx_value_shown(p, s, (u32)s->fallback))
        return s->fallback;
    for (u32 i = 0; i < s->label_count; i++)
        if (rvx_value_shown(p, s, i))
            return (int32_t)i;
    return v;
}

/* A setting's value as text: the label of the value its rows show, with
 * `caption` its caption when the setting has one, On or Off without labels,
 * NULL for a multi-choice. */
static const char *value_text(Pkg *p, uint16_t key, int caption)
{
    const struct rvx_setting *s = rvx_declaration(p, key);
    if (!s || !s->labels)
        return rvx_text(NULL, rvx_get_int(p, key) ? CORE_TEXT(on) : CORE_TEXT(off));
    if (s->screen == RV_SCREEN_KIND_MULTI_CHOICE)
        return NULL;
    int32_t n = rvx_shown_value(p, key);
    if ((u32)n >= s->label_count)
        return NULL;
    return rvx_value_text(p, s, (u32)n, caption);
}

const char *rvx_value_text(Pkg *p, const struct rvx_setting *s, u32 value, int caption)
{
    const char *(*now)(const struct context *, u32) =
        caption ? s->caption_text : s->label_text;
    if (now) {
        struct context ctx = {p, NULL, NULL, NULL, -1, NULL};
        const char *text = now(&ctx, value);
        if (text)
            return text;
    }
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
