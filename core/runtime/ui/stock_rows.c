/* SPDX-License-Identifier: GPL-3.0-only */
/* Apple's Settings rows that the list screens of extensions show (RV_ROW_STOCK). */

#include "menus.h"
#include "screens.h"
#include "runtime/hooks/core_sites.h"

void rvx_set_row(uint8_t *row, u32 item, uint8_t visible, int notify)
{
    if (!row || row[MenuRow_visible] == visible)
        return;
    row[MenuRow_visible] = visible;
    if (notify)
        rvx_notify_item(item);
}

/* The stock Settings rows list screens have claimed (RV_ROW_STOCK), one slot
 * per row of the Settings table. Apple loads the table once and its lists and
 * registry point at its bytes, so a claimed row is hidden there in place. The
 * claims are made at boot and stay: a main module never unloads. */
static struct claim {
    const Pkg *owner;          /* NULL while free */
    const struct screen *list; /* the list screen holding the copy */
    uint8_t wanted;            /* Apple's visibility for the row */
} claims[CORE_SETTINGS_ROWS];

static struct claim *claim_of(u32 item)
{
    u32 i = item - RES_SettingsMenu_About_Item;
    return i < CORE_SETTINGS_ROWS && claims[i].owner ? &claims[i] : NULL;
}

/* The copy in the owner's list shows what Apple asks of the row, once the
 * list is built. */
static void follow(const struct claim *c, u32 item)
{
    const struct core_screen *s = rvx_native_find(c->owner, c->list);
    u32 bytes;
    const void *items =
        s ? osos_resource_get(rvx_bank, Resource_ITEM, s->id + 3, &bytes) : NULL;
    rvx_set_row(items ? (uint8_t *)core_block_with_word(items, MenuRow_id, item, &bytes)
                      : NULL,
                item, c->wanted, 1);
}

int rvx_stock_shown(u32 item)
{
    const struct claim *c = claim_of(item);
    return !c || c->wanted;
}

/* Hides Apple's row `item` in place for the list `d` of `p`. Apple's lists
 * are not built at boot, so nothing is notified. */
RVX_BOOT static int claim(const Pkg *p, const struct screen *d, u32 item)
{
    uint8_t *row = (uint8_t *)core_lists_settings_row(item);
    u32 i = item - RES_SettingsMenu_About_Item;
    if (!row || i >= CORE_SETTINGS_ROWS || claims[i].owner)
        return 0;
    claims[i].owner = p;
    claims[i].list = d;
    claims[i].wanted = row[MenuRow_visible];
    rvx_set_row(row, item, 0, 0);
    return 1;
}

RVX_BOOT u32 rvx_stock_rows_claim(const Pkg *p, const struct rvx_descriptor *d)
{
    u32 n = 0;
    for (u32 j = 0; j < d->screen_count; j++) {
        const struct screen *s = (const struct screen *)d->screens + j;
        for (u32 k = 0; s->kind == RV_SCREEN_KIND_LIST && k < s->list.count; k++)
            if (s->list.rows[k].kind == RV_ROW_KIND_STOCK)
                n += claim(p, s, s->list.rows[k].stock);
    }
    return n;
}

/* The started extension whose main module has the stock row `item` on a list
 * screen, NULL for none. */
static Pkg *declared_elsewhere(const Pkg *p, u32 item)
{
    for (Pkg *o = rvx_packages; o; o = o->next) {
        const struct rvx_descriptor *d =
            o->state == 2 && o != p ? o->modules[0].desc : NULL;
        for (u32 j = 0; d && j < d->screen_count; j++) {
            const struct screen *s = (const struct screen *)d->screens + j;
            for (u32 k = 0; s->kind == RV_SCREEN_KIND_LIST && k < s->list.count; k++)
                if (s->list.rows[k].kind == RV_ROW_KIND_STOCK &&
                    s->list.rows[k].stock == item)
                    return o;
        }
    }
    return NULL;
}

int rvx_stock_rows_valid(Pkg *p, const struct screen *screens, u32 count,
                         int main_module)
{
    for (u32 n = 0; n < count; n++) {
        const struct screen *s = screens + n;
        for (u32 i = 0; s->kind == RV_SCREEN_KIND_LIST && i < s->list.count; i++) {
            if (s->list.rows[i].kind != RV_ROW_KIND_STOCK)
                continue;
            u32 item = s->list.rows[i].stock;
            /* The list's id finds its record when Apple changes the row. */
            if (!main_module || !s->id ||
                item - RES_SettingsMenu_About_Item >= CORE_SETTINGS_ROWS ||
                (rvx_bank && !core_lists_settings_row(item)))
                return 0;
            Pkg *holder = declared_elsewhere(p, item);
            if (holder) {
                p->failure = RVX_FAIL_CONFLICT;
                p->holder = holder;
                return 0;
            }
            /* Each row once per extension. */
            for (u32 j = 0; j <= n; j++) {
                const struct screen *o = screens + j;
                u32 rows = o->kind != RV_SCREEN_KIND_LIST ? 0
                           : j < n                        ? o->list.count
                                                          : i;
                for (u32 k = 0; k < rows; k++)
                    if (o->list.rows[k].kind == RV_ROW_KIND_STOCK &&
                        o->list.rows[k].stock == item)
                        return 0;
            }
        }
    }
    return 1;
}

/* MenuItem_SetVisible: (item, visible). Apple's claimed row stays hidden. */
static u32 set_visible(u32 item, u32 visible, const void *next)
{
    struct claim *c = claim_of(item);
    if (!c)
        return rvx_next(next, item, visible, 0, 0, 0, 0);
    c->wanted = visible != 0;
    follow(c, item);
    return 1;
}

/* Apple's equalizer and backlight pages preview the row the selection model names
 * as they open. Over a screen without a list that row is out of range, and the
 * model answers with a text in place of a picture. */
static u32 preview(void *model, u32 index, const void *next)
{
    return index >= EQ_PresetCount ? 0 : rvx_next(next, (u32)model, index, 0, 0, 0, 0);
}

static u32 preview_backlight(void *model, u32 index, const void *next)
{
    return index >= SettingsBacklight_row_count
               ? 0
               : rvx_next(next, (u32)model, index, 0, 0, 0, 0);
}

static const struct rvx_hook previews[] = {
    {RV_CORE_SITE_SettingsEQ_ShowPreview_SetPreviewIndex_call, (u32)preview, 0,
     RV_HOOK_MODE_FILTER, 0},
    {RV_CORE_SITE_SettingsBacklight_ShowPreview_SetBacklightPreviewIndex_call,
     (u32)preview_backlight, 0, RV_HOOK_MODE_FILTER, 0},
};

void rvx_guard_previews(void)
{
    static uint8_t bound[sizeof previews / sizeof previews[0]];
    for (unsigned i = 0; i < sizeof bound; i++)
        if (!bound[i])
            bound[i] = rvx_bind_core(&previews[i]) == OK;
}

/* The controller of `screen`, or `until` when that is above it; NULL when
 * neither is open. */
static void *open_controller(u32 screen, const void *until)
{
    void *c = rvx_top_controller();
    while (c && c != until && rvx_screen_id(c) != screen)
        c = RV_FIELD(c, ScreenController_below, void *);
    return c;
}

/* Some of Apple's screens leave with a pop to the menu their row is in: Volume
 * Limit and the lock screens to Settings, Stopwatch to Extras or the Main menu,
 * the dialog after a new lock code to Extras.
 * Such a pop ends on the list the row moved to, or on the screen that opened
 * Apple's. A menu that is not open would take every screen with it and stop the
 * firmware: the pop ends on the Main menu. The unlocked iPod goes there from every
 * list. */
static u32 pop_to_screen(u32 screen, u32 push_history, u32 skip_history,
                         const void *next)
{
    int settings = screen == RES_SettingsMenu_Main_Screen;
    int menu = settings || screen == RES_MainMenus_Main_Screen ||
               screen == RES_ExtrasMenu_Screen;
    int unlocked = screen == RES_MainMenus_Main_Screen &&
                   rvx_screen_id(rvx_top_controller()) == RES_LockediPod_Screen;
    struct frame *f = menu && !unlocked ? rvx_top : NULL;
    for (; f; f = f->parent) {
        if (!f->native)
            continue;
        if ((f->stock_above == (settings ? STOCK_SETTING : STOCK_MAIN) &&
             open_controller(screen, f->ctx.controller) == f->ctx.controller) ||
            (settings && f->screen->kind == RV_SCREEN_KIND_LIST &&
             core_lists_stock_count(f->screen))) {
            screen = core_lists_screen_id(f->native, f->split);
            break;
        }
    }
    if (menu && !f && !open_controller(screen, NULL))
        screen = RES_MainMenus_Main_Screen;
    return rvx_next(next, screen, push_history, skip_history, 0, 0, 0);
}

/* NavigatorAction_PopToScreen_call and the lock screens' own call. */
RVX_BOOT_DATA static const struct rvx_hook pop_hooks[] = {
    {RV_SITE_NavigatorAction_PopToScreen_call, (u32)pop_to_screen, INT16_MIN,
     RV_HOOK_MODE_FILTER, 0},
    {RV_CORE_SITE_LockConfirmation_HandleMenu_PopToScreen_call, (u32)pop_to_screen,
     INT16_MIN, RV_HOOK_MODE_FILTER, 0},
};

RVX_BOOT void rvx_pops_bind(void)
{
    for (unsigned i = 0; i < sizeof pop_hooks / sizeof *pop_hooks; i++)
        rvx_bind_core(&pop_hooks[i]);
}

RVX_BOOT void rvx_stock_rows_bind(void)
{
    RVX_BOOT_DATA static const struct rvx_hook visible = {RV_SITE_MenuItem_SetVisible_branch,
                                            (u32)set_visible, INT16_MIN,
                                            RV_HOOK_MODE_FILTER, 0};
    rvx_bind_core(&visible);
}
