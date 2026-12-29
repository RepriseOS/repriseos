/* SPDX-License-Identifier: GPL-3.0-only */

/* An interface on trial. An interface is an extension that stands in for the
 * Main menu or draws the pages of the others (rvx_interface_role). A fault in
 * it can leave the iPod without a menu that works, so the store keeps a state
 * for each of its files:
 *
 *   new     never started. It goes on trial, and the store is written before
 *           any of its code runs.
 *   loaded  it started without becoming the interface.
 *   trial   it became the interface, and nobody has used it yet. A boot that
 *           finds this does not start it and asks.
 *   kept    a button other than Menu opened a screen from it, and the iPod
 *           saved after that.
 *
 * A file is known by the hash of its body, so another build is new again. The
 * library loads when an extension with the capability `interface` starts, and
 * when Previous is held at boot with a state stored. */

#include "runtime/internal.h"
#include "runtime/runtime.h"
#include "runtime/ui/pages.h"
#include "runtime/ui/screens.h"
#include "runtime/services/text.h"
#include "runtime/services/ui_timer.h"
#include "resident/panic/recovery.h"
#include "resident/settings/store.h"
#include "resident/string_equal.h"
#include "osos.h"

enum { ASK_MS = 500 };

/* The first extension that waits for the answer. */
static Pkg *held;

static u32 load(struct reprise_interface *all)
{
    return reprise_store_get(REPRISE_STORE_INTERFACES, all, REPRISE_INTERFACES * sizeof *all) /
           sizeof *all;
}

static u32 state_of(const Pkg *p)
{
    struct reprise_interface all[REPRISE_INTERFACES];
    u32 count = load(all);
    for (u32 i = 0; i < count; i++)
        if (all[i].content == p->hash)
            return all[i].state;
    return REPRISE_INTERFACE_NEW;
}

/* REPRISE_INTERFACE_NEW forgets the file. With no room left a file stays new. */
static void set(u32 content, u32 state)
{
    struct reprise_interface all[REPRISE_INTERFACES + 1];
    u32 count = load(all), at = 0;
    while (at < count && all[at].content != content)
        at++;
    if (at == count && (!state || count == REPRISE_INTERFACES))
        return;
    if (at == count)
        count++;
    if (!state)
        for (count--; at < count; at++)
            all[at] = all[at + 1];
    else
        all[at] = (struct reprise_interface){content, state};
    reprise_store_set(REPRISE_STORE_INTERFACES, all, count * sizeof *all);
}

static void forget_missing(void)
{
    struct reprise_interface all[REPRISE_INTERFACES];
    u32 count = load(all);
    for (u32 i = 0; i < count; i++) {
        const Pkg *p = rvx_packages;
        while (p && p->hash != all[i].content)
            p = p->next;
        if (!p)
            set(all[i].content, REPRISE_INTERFACE_NEW);
    }
}

/* Extensions shows it as turned on and waiting for a restart. */
static void hold(Pkg *p)
{
    p->boot_disabled = 1;
    p->state = 3;
    p->failure = RVX_FAIL_DISABLED;
    if (!held)
        held = p;
}

/* Before the first extension starts. */
static void boot(void)
{
    forget_missing();
    u32 content = reprise_recovery_interface();
    int fresh = 0;
    for (Pkg *p = rvx_packages; p; p = p->next) {
        if (p->state || !rvx_is_interface(p))
            continue;
        if (p->hash == content)
            set(content, REPRISE_INTERFACE_TRIAL);
        u32 state = state_of(p);
        if (state == REPRISE_INTERFACE_TRIAL)
            hold(p);
        if (state == REPRISE_INTERFACE_NEW) {
            set(p->hash, REPRISE_INTERFACE_TRIAL);
            fresh = 1;
        }
    }
    if (!fresh)
        return;
    int written = reprise_store_flush();
    for (Pkg *p = rvx_packages; p; p = p->next) {
        if (p->state || !rvx_is_interface(p))
            continue;
        u32 state = state_of(p);
        if (state == REPRISE_INTERFACE_NEW || (state == REPRISE_INTERFACE_TRIAL && !written))
            hold(p);
    }
}

static char question[96];

static const char *message(const struct context *ctx)
{
    const char *from = rvx_text(NULL, CORE_TEXT(interface, keep_using));
    char *to = question, *end = question + sizeof question;
    while (*from && to + 1 < end)
        if (from[0] == '%' && from[1] == 's') {
            to += rvx_copy_text(to, (u32)(end - to),
                                rvx_text(ctx->arg, RV_TEXT_MANIFEST_NAME));
            from += 2;
        } else {
            *to++ = *from++;
        }
    *to = 0;
    return question;
}

/* Yes makes the file new: it starts on trial again after the restart. */
static int chosen(const struct context *ctx, u32 index)
{
    Pkg *p = ctx->arg;
    if (index) {
        rvx_startup_set(p, 0);
    } else {
        set(p->hash, REPRISE_INTERFACE_NEW);
        reprise_restart_device();
    }
    return 1;
}

static const char *title(const struct context *ctx)
{
    (void)ctx;
    return "RepriseOS";
}

static const uint16_t buttons[] = {CORE_TEXT(interface, yes), CORE_TEXT(interface, no)};
static const struct screen dialog = {
    .id = "core.trial",
    .title_text = title,
    .kind = RV_SCREEN_KIND_DIALOG,
    .dialog = {.detail = CORE_TEXT(interface, not_started),
               .buttons = buttons,
               .count = 2,
               .initial = 1,
               .message_text = message,
               .chosen = chosen},
};

/* Over the Main menu, Apple's or that of another interface. */
static int ready(void)
{
    void *top = rvx_top_controller();
    if (!top || pages_busy())
        return 0;
    const struct frame *f = rvx_frame_of(top);
    return f ? f->root && f->settled
             : rvx_screen_id(top) == RES_MainMenus_Main_Screen &&
                   !RV_FIELD(top, MainMenuController_opens_other_screen, uint8_t);
}

/* Once per boot. Without memory for the dialog the next boot asks. */
static void ask(struct rvx_ui_timer *timer)
{
    if (ready())
        rvx_open_core(&dialog, held, NULL, 1);
    else
        rvx_ui_timer_start(timer, ASK_MS);
}

static struct rvx_ui_timer timer = {.fired = ask};

/* After the last extension started. */
static void started(void)
{
    for (const Pkg *p = rvx_packages; p; p = p->next)
        if (!p->boot_disabled && state_of(p) == REPRISE_INTERFACE_TRIAL &&
            !rvx_interface_role(p))
            set(p->hash, REPRISE_INTERFACE_LOADED);
    if (held)
        rvx_ui_timer_start(&timer, ASK_MS);
}

/* Previous was held at boot: the user may have been trapped. */
static void ask_again(void)
{
    struct reprise_interface all[REPRISE_INTERFACES];
    u32 count = load(all);
    for (u32 i = 0; i < count; i++)
        if (all[i].state == REPRISE_INTERFACE_KEPT)
            set(all[i].content, REPRISE_INTERFACE_TRIAL);
}

/* `p` becomes the interface. UI task. */
static int take(const Pkg *p)
{
    u32 before = state_of(p);
    if (before >= REPRISE_INTERFACE_TRIAL)
        return OK;
    set(p->hash, REPRISE_INTERFACE_TRIAL);
    if (state_of(p) == REPRISE_INTERFACE_TRIAL && reprise_store_flush())
        return OK;
    set(p->hash, before);
    return RV_DISK_ERROR;
}

/* A save, before the store is written. The player saves on its own task, also
 * while the UI hangs. A black screen lets the UI run on, so the trial ends only
 * after a button opened a screen. One that gave the menus back is no interface. */
static void saved(void)
{
    if (!rvx_on_ui_task())
        return;
    for (const Pkg *p = rvx_packages; p; p = p->next) {
        if (p->state != 2 || state_of(p) != REPRISE_INTERFACE_TRIAL)
            continue;
        int role = rvx_interface_role(p);
        if (!role)
            set(p->hash, REPRISE_INTERFACE_LOADED);
        else if (role == RVX_INTERFACE_RUNS && p->used)
            set(p->hash, REPRISE_INTERFACE_KEPT);
    }
}

/* The restart the user asked for in Extensions answers Yes. */
static void restart(void)
{
    for (const Pkg *p = rvx_packages; p; p = p->next)
        if (p->boot_disabled && !p->disabled && state_of(p) == REPRISE_INTERFACE_TRIAL)
            set(p->hash, REPRISE_INTERFACE_NEW);
}

/* The file of the interface whose screen shows, 0 for none. In the panic
 * handler: reads memory only. The crash may have damaged the frame, so its screen
 * is read once its drawer is a package. */
static u32 on_screen(void)
{
    const struct frame *f = rvx_top;
    const Pkg *drawer = f && !f->covered && !f->leaving ? rvx_drawer(f) : NULL;
    const struct rvx_pages_calls *pages = rvx_pages_library();
    const Pkg *over = pages ? pages->drawn_drawer() : NULL;
    if (over)
        drawer = over;
    unsigned walked = 0;
    for (const Pkg *p = rvx_packages; p && walked < 64; p = p->next, walked++)
        if (p == drawer)
            return (over || f->screen->kind == RV_SCREEN_KIND_CANVAS) &&
                           state_of(p) >= REPRISE_INTERFACE_TRIAL
                       ? p->hash
                       : 0;
    return 0;
}

static int on_trial(const Pkg *p)
{
    return state_of(p) != REPRISE_INTERFACE_KEPT;
}

const struct rvx_trial_calls rvx_trial_calls = {boot,  started, ask_again, take,
                                                saved, restart, on_screen, on_trial};
