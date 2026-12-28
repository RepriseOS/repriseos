/* SPDX-License-Identifier: GPL-3.0-only */
/* Apple's Settings rows that the list screens of extensions show (RV_ROW_STOCK). */

#include "menus.h"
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

/* 1 when `item` is a stock row of a list screen of a started extension's
 * main module. */
static int declared_elsewhere(const Pkg *p, u32 item)
{
    for (const Pkg *o = rvx_packages; o; o = o->next) {
        const struct rvx_descriptor *d =
            o->state == 2 && o != p ? o->modules[0].desc : NULL;
        for (u32 j = 0; d && j < d->screen_count; j++) {
            const struct screen *s = (const struct screen *)d->screens + j;
            for (u32 k = 0; s->kind == RV_SCREEN_KIND_LIST && k < s->list.count; k++)
                if (s->list.rows[k].kind == RV_ROW_KIND_STOCK &&
                    s->list.rows[k].stock == item)
                    return 1;
        }
    }
    return 0;
}

int rvx_stock_rows_valid(const Pkg *p, const struct screen *screens, u32 count,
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
                (rvx_bank && !core_lists_settings_row(item)) ||
                declared_elsewhere(p, item))
                return 0;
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

/* MenuItem_SetVisible_branch. */
RVX_BOOT_DATA static const struct rvx_hook visible = {0x9c27e8b1, (u32)set_visible,
                                                      -32768, 0, 0};

/* NavigatorAction_PopToScreen_call and the lock screens' own call. */
RVX_BOOT_DATA static const struct rvx_hook pops[] = {
    {0xc8e9acee, (u32)rvx_pop_to_screen, -32768, 0, 0},
    {RV_CORE_SITE_LockConfirmation_HandleMenu_PopToScreen_call, (u32)rvx_pop_to_screen,
     -32768, 0, 0},
};

RVX_BOOT void rvx_stock_rows_bind(void)
{
    rvx_bind_core(&visible);
}

RVX_BOOT void rvx_pops_bind(void)
{
    for (unsigned i = 0; i < sizeof pops / sizeof pops[0]; i++)
        rvx_bind_core(&pops[i]);
}
