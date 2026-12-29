/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define _Static_assert(...)
#define REPRISE_PATCH_H
#define PATCH_ARM
#include "../../../core/runtime/internal.h"
#include "../../../core/runtime/ui/screens.h"
#include "../../../core/runtime/services/ui_timer.h"
#undef _Static_assert
#include "../../../core/resident/settings/store.h"

static void *application;
static int ui = 1;
int rvx_on_ui_task(void) { return ui; }
static uint8_t app_state[App_disk_mode_state + 1], controller[1024];
#undef ADDR_App
#define ADDR_App ((uintptr_t)&application)

Pkg *rvx_packages;
struct frame *rvx_top;

/* The store in memory and on the disk. */
static uint8_t memory[128], disk[128];
static u32 memory_bytes, disk_bytes, flushes;
static int broken;
uint32_t reprise_store_get(uint32_t key, void *out, uint32_t capacity)
{
    assert(key == REPRISE_STORE_INTERFACES);
    u32 n = memory_bytes < capacity ? memory_bytes : capacity;
    memcpy(out, memory, n);
    return n;
}
void reprise_store_set(uint32_t key, const void *data, uint32_t size)
{
    assert(key == REPRISE_STORE_INTERFACES && size <= REPRISE_INTERFACES * 8);
    memcpy(memory, data, size);
    memory_bytes = size;
}
int reprise_store_flush(void)
{
    flushes++;
    if (broken)
        return 0;
    memcpy(disk, memory, sizeof disk);
    disk_bytes = memory_bytes;
    return 1;
}
static u32 crashed, capability = ~0u, off, restarts;
uint32_t reprise_recovery_interface(void) { u32 c = crashed; crashed = 0; return c; }
int rvx_is_interface(const Pkg *p) { return capability >> (p->hash & 31) & 1; }
int rvx_startup_set(Pkg *p, int on) { assert(!on); off = p->hash; return OK; }
static const Pkg *holder;
static int role;
int rvx_interface_role(const Pkg *p) { return p == holder ? role : 0; }
const char *rvx_text(const Pkg *p, uint16_t id) { (void)id; return p ? "Renew" : "Keep using %s?"; }
static int reprise_restart(void) { restarts++; return 0; }
int reprise_restart_device(void) { return reprise_restart(); }
static struct rvx_ui_timer *armed;
void rvx_ui_timer_start(struct rvx_ui_timer *t, uint32_t ms) { (void)ms; armed = t; }
void *rvx_top_controller(void) { return controller; }
struct frame *rvx_frame_of(void *c) { (void)c; return rvx_top; }
static u32 shown_id = RES_MainMenus_Main_Screen;
u32 rvx_screen_id(void *c) { (void)c; return shown_id; }
static const struct screen *opened;
static struct context asked;
int rvx_open_core(const struct screen *s, void *arg, void *c, int stock)
{
    assert(!c && stock);
    opened = s;
    asked.arg = arg;
    return OK;
}
#include "../../../core/runtime/services/text.h"
#undef CORE_TEXT
#define CORE_TEXT(...) 1
#include "../../../core/runtime/libraries/trial/trial.c"

static const Pkg *lock_drawn;
static const Pkg *lock_drawer(void) { return lock_drawn; }
static const struct rvx_pages_calls pages = {.drawn_drawer = lock_drawer};
const struct rvx_pages_calls *rvx_pages_library(void) { return &pages; }

static Pkg packages[10];
static void fresh_boot(u32 count)
{
    memcpy(memory, disk, sizeof memory);
    memory_bytes = disk_bytes;
    held = NULL; armed = NULL; opened = NULL; holder = NULL; role = 0; rvx_top = NULL;
    flushes = 0;
    rvx_packages = count ? packages : NULL;
    for (u32 i = 0; i < count; i++) {
        u32 hash = packages[i].hash;
        packages[i] = (Pkg){.hash = hash, .next = i + 1 < count ? &packages[i + 1] : NULL};
    }
}
static void run(void)
{
    for (Pkg *p = rvx_packages; p; p = p->next)
        if (!p->state)
            p->state = 2;
}

int main(void)
{
    Pkg *a = packages;
    application = app_state;
    app_state[App_disk_mode_state] = DiskModeState_Idle;
    for (u32 i = 0; i < 10; i++)
        packages[i].hash = 0x100 + i;
    capability = 1;

    /* New: written before it starts. A hang then asks at the next boot. */
    fresh_boot(2);
    boot();
    assert(flushes == 1 && !a->state && !packages[1].state && disk_bytes == 8);
    fresh_boot(2);
    boot();
    assert(!flushes && a->state == 3 && a->boot_disabled && a->failure == RVX_FAIL_DISABLED);
    started();
    assert(armed);
    shown_id = RES_Lock_Screen;
    ask(armed);
    assert(!opened);
    shown_id = RES_MainMenus_Main_Screen;
    ask(armed);
    assert(opened && asked.arg == a && !strcmp(opened->dialog.message_text(&asked), "Keep using Renew?"));
    /* No turns it off, Yes makes it new and restarts. */
    assert(opened->dialog.chosen(&asked, 1) && off == a->hash && !restarts);
    assert(opened->dialog.chosen(&asked, 0) && restarts == 1);
    reprise_store_flush();
    fresh_boot(2);
    boot();
    assert(!a->state && flushes == 1);

    /* It never became the interface: not asked, and new code is watched later. */
    run();
    started();
    assert(state_of(a) == REPRISE_INTERFACE_LOADED && !armed);
    reprise_store_flush();
    fresh_boot(2);
    boot();
    assert(!flushes && !a->state);
    run();
    assert(take(a) == OK && flushes == 1 && take(a) == OK && flushes == 1);
    holder = a;
    role = RVX_INTERFACE_WAITS;
    started();
    saved();
    assert(state_of(a) == REPRISE_INTERFACE_TRIAL);
    role = RVX_INTERFACE_RUNS;
    /* Nobody used it, as with a black screen. */
    saved();
    assert(state_of(a) == REPRISE_INTERFACE_TRIAL && on_trial(a));
    a->used = 1;
    ui = 0;
    saved();
    assert(state_of(a) == REPRISE_INTERFACE_TRIAL);
    ui = 1;
    saved();
    assert(state_of(a) == REPRISE_INTERFACE_KEPT && !on_trial(a));
    /* The crash handler names it while its canvas shows. */
    struct screen canvas = {.kind = RV_SCREEN_KIND_CANVAS}, list = {.kind = RV_SCREEN_KIND_LIST};
    struct frame f = {.ctx.self = a, .screen = &canvas};
    rvx_top = &f;
    assert(on_screen() == a->hash);
    f.screen = &list;
    assert(!on_screen());
    /* A damaged frame: the screen of an unknown drawer is not read. */
    f.ctx.self = (Pkg *)&f;
    f.screen = (const struct screen *)8;
    assert(!on_screen());
    f.ctx.self = a;
    f.screen = &canvas;
    f.covered = 1;
    assert(!on_screen());
    /* Its drawing of a lock screen, which is no frame, also after a start while locked. */
    lock_drawn = a;
    assert(on_screen() == a->hash);
    rvx_top = NULL;
    assert(on_screen() == a->hash);
    lock_drawn = NULL;
    assert(!on_screen());
    reprise_store_flush();
    fresh_boot(2);
    boot();
    assert(!flushes && !a->state);
    /* That crash asks, and so does a boot with Previous held. */
    crashed = a->hash;
    fresh_boot(2);
    boot();
    assert(a->state == 3 && !flushes);
    fresh_boot(0);
    ask_again();
    reprise_store_flush();
    fresh_boot(2);
    boot();
    assert(a->state == 3);
    /* The restart from Extensions starts it again. */
    restart();
    assert(state_of(a) == REPRISE_INTERFACE_NEW);

    /* One that gave the menus back is no interface at the next save. */
    fresh_boot(2);
    disk_bytes = 0;
    memory_bytes = 0;
    run();
    assert(take(a) == OK && state_of(a) == REPRISE_INTERFACE_TRIAL);
    saved();
    assert(state_of(a) == REPRISE_INTERFACE_LOADED);

    /* No write, no start. */
    disk_bytes = 0;
    broken = 1;
    fresh_boot(1);
    boot();
    assert(a->state == 3 && held == a);
    disk_bytes = 0;
    fresh_boot(1);
    assert(take(a) == RV_DISK_ERROR && state_of(a) == REPRISE_INTERFACE_NEW);
    broken = 0;

    /* Another build is new; the old one's state goes. */
    fresh_boot(1);
    boot();
    a->hash = 0x120;
    fresh_boot(1);
    boot();
    assert(!a->state && disk_bytes == 8);
    /* The ninth interface waits. */
    capability = ~0u;
    a->hash = 0x100;
    disk_bytes = 0;
    fresh_boot(9);
    boot();
    for (u32 i = 0; i < 9; i++)
        assert(packages[i].state == (i == 8 ? 3 : 0));
    puts("PASS: interface trial");
    return 0;
}
