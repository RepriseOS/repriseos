/* SPDX-License-Identifier: GPL-3.0-only */

/* Apple's music reload and the dialog that offers it. The reload is the one
 * Apple runs after disk mode: App_PrepareDiskMode saves everything and drops
 * the TrackData and the browsers' lists, the disk-mode state steps to Active
 * with the flag that skips the real disk mode, and App_StartMusicLoading runs
 * Library_LoadDatabases on its own task; its poll finishes through
 * App_ExitDiskMode, back on the main menu, which pops the runtime's loading
 * screen pushed over it. One runtime dialog serves every caller: its title
 * and detail are read on every draw, so they point at the caller's strings
 * until the caller goes. The other texts are the runtime's (text.c). */

#include "screens.h"
#include "resident/patch.h"
#include "rv_sites.h"

static int chosen(const struct context *ctx, u32 index);

static const uint16_t buttons[] = {CORE_TEXT(reload), CORE_TEXT(later)};

/* The caller's title and detail while the dialog is up, NULL otherwise. */
static const char *offer_title, *offer_detail;

static const char *offer_title_text(const struct context *ctx)
{
    (void)ctx;
    return offer_title;
}

static const char *offer_detail_text(const struct context *ctx)
{
    (void)ctx;
    return offer_detail;
}

static const struct screen dialog = {
    .id = "core.reload",
    .title_text = offer_title_text,
    .kind = RV_SCREEN_KIND_DIALOG,
    .dialog = {.message = CORE_TEXT(reload_library_question),
               .buttons = buttons,
               .count = 2,
               .initial = 1,
               .detail_text = offer_detail_text,
               .chosen = chosen},
};

/* Apple's load progress, the range its disk-mode Loading bar reads; its
 * poll moves it while the databases load. */
static void load_bar(const struct context *ctx, u32 *value, u32 *maximum)
{
    (void)ctx;
    uint8_t *model = *(uint8_t **)ADDR_DiskModeModel_Instance;
    if (!model)
        return;
    int32_t at = RV_FIELD(model, DiskModeModel_progress_value, int32_t);
    int32_t end = RV_FIELD(model, DiskModeModel_progress_maximum, int32_t);
    *value = at > 0 ? (u32)at : 0;
    *maximum = end > 0 ? (u32)end : 0;
}

/* The title is the caller's, copied: the screen outlives a caller that goes
 * during the load. */
static char loading_title[32];

/* A cut title ends on a whole UTF-8 character. */
static void copy_title(const char *title)
{
    char *end =
        core_put_text(loading_title, loading_title + sizeof loading_title, title);
    if (((uint8_t)title[end - loading_title] & 0xc0) != 0x80)
        return;
    while (end > loading_title && ((uint8_t)end[-1] & 0xc0) == 0x80)
        end--;
    if (end > loading_title)
        end--;
    *end = 0;
}

static const char *loading_title_text(const struct context *ctx)
{
    (void)ctx;
    return loading_title;
}

static const struct screen loading = {
    .id = "core.loading",
    .title_text = loading_title_text,
    .kind = RV_SCREEN_KIND_PROGRESS,
    .progress = {.message = CORE_TEXT(reloading_media_library), .bar = load_bar},
};

static Pkg *caller;
static void (*later)(void *);
static void *later_arg;
static uint8_t choosing; /* inside the dialog's chosen */

static void forget(void)
{
    caller = NULL;
    later = NULL;
    later_arg = NULL;
    offer_title = NULL;
    offer_detail = NULL;
}

/* In disk mode Apple hands the volumes to the computer: it closes the fonts
 * and unmounts the built-in volume they live on. The runtime's reload hands
 * nothing over, so both steps are skipped: the open fonts draw any title
 * while the library loads, and the load finds the volume mounted. */
static uint8_t reloading;

static u32 handover(const void *next)
{
    if (reloading)
        return 0;
    rvx_library_disk_mode();
    return rvx_next(next, 0, 0, 0, 0, 0, 0);
}

/* The last step before Apple waits for every open file. The databases are gone. One that
 * follows can lack the ArtworkDB, whose import counts too. */
static u32 volumes_go(const void *next)
{
    rvx_artwork_loads++;
    if (reloading)
        return 0;
    rvx_library_disk_mode();
    rvx_files_hand_over();
    return rvx_next(next, 0, 0, 0, 0, 0, 0);
}

static const struct rvx_hook handover_hooks[] = {
    {RV_SITE_System_PrepareDiskMode_FontCacheCloseAll_call, (u32)handover, 0,
     RV_HOOK_MODE_FILTER, 0},
    {RV_SITE_System_PrepareDiskMode_ReleaseVolumes_call, (u32)volumes_go, 0,
     RV_HOOK_MODE_FILTER, 0},
};

static void *app(void)
{
    return *(void **)ADDR_App;
}

/* Disk mode leaves Idle for the reload and returns once the load has ended. */
static int idle(void)
{
    return app() && RV_FIELD(app(), App_disk_mode_state, uint8_t) == DiskModeState_Idle;
}

/* Only from Idle with the data volume the OS's: a sync or another disk-mode
 * step in progress would ignore the state steps after the library was
 * dropped, and App_StartMusicLoading returns early unless the arbiter's owner
 * is DiskClient. The slideshow of a canvas reads the photo database, which a reload
 * frees. A voice memo that records would lose the screen with its buttons. */
static int ready(void)
{
    for (const struct frame *f = rvx_top; f; f = f->parent)
        if (f->stock_above == STOCK_SLIDESHOW)
            return 0;
    if (!rvx_ready())
        return 0;
    const void *memos = NATIVE_CALL(VoiceMemos_Get)();
    return !(memos && RV_FIELD(memos, VoiceMemos_recording, uint8_t)) &&
           rvx_top_controller() && idle() && !rvx_locked() &&
           RV_FIELD((void *)ADDR_StorageArbiter, StorageArbiter_owner, void *) ==
               (void *)ADDR_DiskClient;
}

/* The loading screen goes up first: without it the reload does not start. */
static int reload(Pkg *p, const char *title)
{
    if (!ready())
        return RV_NOT_READY;
    copy_title(title ? title : "");
    if (rvx_open_core(&loading, NULL, NULL, 1) != OK)
        return NO_MEMORY;
    void *a = app();
    rvx_library_reloading(p);
    reloading = 1;
    NATIVE_CALL(App_PrepareDiskMode)(a);
    /* That stopped the player and freed the songs, but the Now Playing model
     * still has the last one. Its progress bar would read the freed song when the
     * next one starts. Before real disk mode DiskMode_ClientsAllowEntry drops the
     * item, and this reload does not run it. */
    rvx_refresh_now_playing();
    reloading = 0;
    NATIVE_CALL(App_SetDiskModeState)(a, DiskModeState_Requested);
    NATIVE_CALL(App_SetDiskModeState)(a, DiskModeState_Waiting);
    NATIVE_CALL(App_SetDiskModeState)(a, DiskModeState_Entering);
    NATIVE_CALL(App_SetDiskModeState)(a, DiskModeState_Active);
    NATIVE_CALL(App_StartMusicLoading)(a);
    return OK;
}

/* The loading screen is titled with the caller's name. */
int rvx_library_reload(Pkg *p)
{
    if (!p)
        return BAD_ARGUMENT;
    return reload(p, rvx_text(p, RV_TEXT_MANIFEST_NAME));
}

/* Reload leaves the dialog under the loading screen: the load's finish pops
 * both to the main menu, also when the caller sits on the main menu. */
static int chosen(const struct context *ctx, u32 index)
{
    (void)ctx;
    if (index != 0) {
        if (later) {
            choosing = 1;
            later(later_arg);
            choosing = 0;
        }
        return 1;
    }
    return reload(caller, offer_title) != OK;
}

static int dialog_open(void)
{
    for (struct frame *f = rvx_top; f; f = f->parent)
        if (f->screen == &dialog)
            return 1;
    return 0;
}

int rvx_library_reload_offer(Pkg *p, const char *title, const char *detail,
                             void (*later_)(void *), void *arg)
{
    if (!p || !title)
        return BAD_ARGUMENT;
    if (dialog_open())
        return CONFLICT;
    if (!ready())
        return RV_NOT_READY;
    caller = p;
    later = later_;
    later_arg = arg;
    offer_title = title;
    offer_detail = detail;
    if (rvx_open_core(&dialog, NULL, rvx_origin ? rvx_origin->controller : NULL, 1) ==
        OK)
        return OK;
    forget();
    return NO_MEMORY;
}

void rvx_forget_reload(Pkg *p, const void *start, u32 bytes)
{
    if (!caller || caller != p)
        return;
    const void *pointers[] = {(const void *)later, later_arg, offer_title, offer_detail};
    int inside = 0;
    for (u32 i = 0; i < sizeof pointers / sizeof pointers[0] && !inside; i++)
        inside = (uintptr_t)pointers[i] - (uintptr_t)start < bytes;
    if (!inside)
        return;
    /* From inside Later the dialog's own event pops it once `later` returns. */
    struct frame *top = rvx_shown();
    int open = top && top->screen == &dialog && !choosing;
    forget();
    if (open && idle())
        rvx_pop(NULL);
}

void rvx_reload_register(void)
{
    for (u32 i = 0; i < sizeof handover_hooks / sizeof handover_hooks[0]; i++)
        rvx_bind_core(handover_hooks + i);
}
