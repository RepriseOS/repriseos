/* SPDX-License-Identifier: GPL-3.0-only */
/* What selecting a row does, and where a screen may open. */

#include "screens.h"
#include "osos.h"

/* A declared choice, multi-choice or slider screen for the setting, with its
 * own title and icon, instead of the one the core would make from the setting. */
static const struct screen *declared_setting_screen(Pkg *p, uint16_t key,
                                                    unsigned *module)
{
    for (unsigned i = 0; i < p->manifest->modules; i++) {
        const struct rvx_module *m = p->modules + i;
        if (!m->desc)
            continue;
        const struct screen *screens = m->desc->screens;
        for (u32 j = 0; j < m->desc->screen_count; j++) {
            const struct screen *s = screens + j;
            if ((s->kind == RV_SCREEN_KIND_CHOICE ||
                 s->kind == RV_SCREEN_KIND_MULTI_CHOICE ||
                 s->kind == RV_SCREEN_KIND_SLIDER) &&
                s->choice.key == key) {
                *module = i;
                return s;
            }
        }
    }
    return NULL;
}

/* Runs a row's selection; for a row that opens a screen, whether it did. */
int rvx_act(const struct context *ctx, const struct row *r, const struct pane *pane)
{
    Pkg *p = ctx->self;
    switch (r->kind) {
    case RV_ROW_KIND_PUSH:
        return rvx_open(p, r->screen, NULL, ctx->controller);
    case RV_ROW_KIND_ACTION:
        if (r->action)
            r->action(ctx);
        break;
    case RV_ROW_KIND_SETTING: {
        /* A choice, multi-choice or slider screen of the setting opens: a
         * declared one, else the one a labelled int with a screen kind makes.
         * Otherwise Select steps a labelled int from the label the row shows
         * to the next shown one, as stock Shuffle and Repeat do, and flips
         * anything else. */
        const struct rvx_setting *s = rvx_declaration(p, r->key);
        unsigned module = 0;
        const struct screen *declared = declared_setting_screen(p, r->key, &module);
        int generated =
            s && s->type == RV_SETTING_TYPE_INT && s->labels && s->label_count &&
            (s->screen == RV_SCREEN_KIND_CHOICE || s->screen == RV_SCREEN_KIND_SLIDER ||
             s->screen == RV_SCREEN_KIND_MULTI_CHOICE);
        if (!declared && !generated) {
            int32_t v = rvx_shown_value(p, r->key);
            if (s && s->labels && s->label_count) {
                for (u32 n = 0; n < s->label_count; n++) {
                    v = (u32)v + 1 >= s->label_count ? 0 : v + 1;
                    if (rvx_value_shown(p, s, (u32)v))
                        break;
                }
            } else {
                v = !v;
            }
            /* A declared int without labels stays in its range. */
            if (s && s->type == RV_SETTING_TYPE_INT && !s->labels)
                rvx_set_int(p, r->key, v);
            else
                rvx_write_setting(p, r->key, RV_SETTING_TYPE_INT, &v, sizeof v);
        } else {
            struct frame *f = rvx_new_frame(p, NULL);
            if (!f)
                return NO_MEMORY;
            if (declared) {
                f->module = module;
                f->screen = declared;
            } else {
                f->screen = &f->setting_screen;
                f->setting_screen.title = s->label;
                f->setting_screen.kind = s->screen;
                f->setting_screen.choice.key = r->key;
                f->setting_screen.choice.labels = s->labels;
                f->setting_screen.choice.count = s->label_count;
                /* The opener's picture; a computed one gives none. */
                f->setting_screen.bitmap = pane && !pane->image ? pane->bitmap : NULL;
            }
            int result = rvx_present(f, ctx->controller);
            osos_ui_invalidate();
            return result;
        }
        osos_ui_invalidate();
        break;
    }
    }
    return OK;
}

u32 rvx_screen_id(void *controller)
{
    return ((u32 (*)(void *))osos_method(
        controller, ScreenController_screen_id_method))(controller);
}

/* Apple ends a game when a screen covers it and sets the selected index to -1. Back
 * on the game's screen it starts list entry -1 and faults. The game's screen
 * closes before another one opens. The list the game was started from is below it. */
int rvx_leave_game(void)
{
    void *top = rvx_top_controller();
    if (!top || rvx_screen_id(top) != RES_Game_Screen)
        return 0;
    uint16_t *saved = &RV_FIELD(NATIVE_CALL(UI_GetLayoutManager)(),
                                LayoutManager_saved_transition, uint16_t);
    *saved = Transition_Instant;
    ((int (*)(void *, u32))ADDR_ScreenController_PopSelf)(top, 0);
    if (*saved == Transition_Instant)
        *saved = Transition_Standard;
    return 1;
}

/* A screen over a lock screen is a way around the lock. */
int rvx_locked(void)
{
    void *top = rvx_top_controller();
    switch (top ? rvx_screen_id(top) : 0) {
    case RES_Lock_Screen:
    case RES_LockConfirmation_Screen:
    case RES_LockediPod_Screen:
    case RES_VolumeLimitLock_Screen:
        return 1;
    default:
        return 0;
    }
}

int rv_ui_popup_should_wait(void)
{
    void *top = rvx_top_controller();
    switch (top ? rvx_screen_id(top) : 0) {
    case RES_Game_Screen:
    case RES_NowPlaying_Screen_TVOutAsk:
    case RES_NowPlaying_Screen_TVOut_ConnectCable:
    case RES_NowPlaying_Screen_Video_TVOut:
        return 1;
    case RES_NowPlaying_Screen:
        return RV_FIELD(top, MusicNowPlayingScreenController_item_is_video, uint8_t);
    default:
        return rvx_locked();
    }
}
