/* SPDX-License-Identifier: GPL-3.0-only */
/* Where a pop to one of Apple's menus ends. */
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wincompatible-pointer-types"
#define _Static_assert(...)
#include "../../../core/apple/osos.h"
#include "../../../core/resident/patch.h"
#undef PATCH_ARM
#define PATCH_ARM
#include "../../../core/runtime/internal.h"
#include "../../../core/runtime/ui/menus.h"
#include "../../../core/runtime/ui/screens.h"
#undef _Static_assert

/* Controllers from the top down, each with its screen's id. The pointer to the one below
 * lies on 8 bytes, as the host wants it. */
static _Alignas(8) uint8_t room[4 * 512 + 8 - ScreenController_below % 8];
#define controllers ((uint8_t(*)[512])(room + 8 - ScreenController_below % 8))
static u32 ids[4], count, went;
static struct frame list;

void *rvx_top_controller(void) { return controllers[0]; }
u32 rvx_screen_id(void *c)
{
    return ids[((uint8_t *)c - controllers[0]) / sizeof controllers[0]];
}
static u32 go(u32 screen) { return went = screen; }
#define core_lists_screen_id(native, split) 0x71000001u
#define core_lists_stock_count(screen) 0
#define osos_resource_get(...) NULL
/* A hook holds its function in 32 bits. */
struct host_hook {
    uint32_t site;
    uintptr_t function;
    int order;
    uint32_t mode, flags;
};
#define rvx_hook host_hook
#define rvx_bind_core host_bind
static int host_bind(const struct host_hook *hook) { return OK; }
#define rvx_next(next, screen, ...) go((uint32_t)(screen))
#define rvx_set_row own_set_row
#define rvx_stock_shown own_stock_shown
#define rvx_stock_rows_claim own_stock_rows_claim
#define rvx_stock_rows_valid own_stock_rows_valid
#define u32 uintptr_t
#include "../../../core/runtime/ui/stock_rows.c"
#undef u32

struct frame *rvx_top;
void *rvx_bank;
Pkg *rvx_packages;
const uint8_t *core_lists_settings_row(uint32_t item) { return NULL; }
void rvx_notify_item(u32 item) {}
const struct core_screen *rvx_native_find(const Pkg *p, const struct screen *s)
{
    return NULL;
}
const uint8_t *core_block_with_word(const void *data, uint32_t at, uint32_t word,
                                    uint32_t *bytes)
{
    return NULL;
}

static void stack(u32 a, u32 b, u32 c, u32 d)
{
    const u32 all[] = {a, b, c, d};
    for (count = 0; count < 4; count++) {
        ids[count] = all[count];
        RV_FIELD(controllers[count], ScreenController_below, void *) =
            count < 3 ? controllers[count + 1] : NULL;
    }
}

static u32 pop(u32 screen)
{
    pop_to_screen(screen, 1, 0, NULL);
    return went;
}

int main(void)
{
    static const struct screen canvas = {.kind = RV_SCREEN_KIND_CANVAS};
    struct core_screen native = {0};
    list = (struct frame){.screen = &canvas,
                          .native = &native,
                          .ctx.controller = controllers[1],
                          .stock_above = STOCK_MAIN};
    rvx_top = &list;

    /* Stopwatch goes back to the list that opened it. */
    stack(RES_Stopwatch_Screen, 0x71000001, RES_MainMenus_Main_Screen, 0);
    assert(pop(RES_MainMenus_Main_Screen) == 0x71000001);
    /* A menu that is not open. */
    rvx_top = NULL;
    assert(pop(RES_ExtrasMenu_Screen) == RES_MainMenus_Main_Screen);
    rvx_top = &list;

    /* The unlocked iPod goes to the Main menu, a new code back to the list. */
    stack(RES_LockediPod_Screen, 0x71000001, RES_MainMenus_Main_Screen, 0);
    assert(pop(RES_MainMenus_Main_Screen) == RES_MainMenus_Main_Screen);
    ids[0] = RES_LockConfirmation_Screen;
    assert(pop(RES_ExtrasMenu_Screen) == 0x71000001);
    puts("PASS: pops to a menu");
    return 0;
}
