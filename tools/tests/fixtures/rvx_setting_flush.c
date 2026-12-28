/* SPDX-License-Identifier: GPL-3.0-only */
/* A setting the disk refuses stays unwritten, for the result of rv_setting_flush, until
 * a later save writes it. */
/* The firmware's addresses fit 32 bits, the host's do not. */
#pragma GCC diagnostic ignored "-Wpragmas"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunknown-warning-option"
#pragma GCC diagnostic ignored "-Wint-to-pointer-cast"
#pragma GCC diagnostic ignored "-Wint-to-void-pointer-cast"
#pragma GCC diagnostic ignored "-Wpointer-to-int-cast"
#pragma GCC diagnostic ignored "-Wvoid-pointer-to-int-cast"
#define _Static_assert(...)
#include "../../../core/apple/osos.h"
#include "../../../core/resident/patch.h"
#include "../../../core/runtime/internal.h"
#include "fake_files.h"
#undef _Static_assert
static void *allocate(u32 bytes);
static void release(void *block);
#define osos_import_alloc allocate
#define osos_import_free release
#include "../../../core/runtime/services/values.c"

Pkg *rvx_packages;
void (*volatile rvx_trace_probe)(u32 kind, u32 argument);
static uint32_t heap[256], used;

static void *allocate(u32 bytes)
{
    void *block = heap + used;
    used += (bytes + 15) / 16 * 4;
    assert(used <= sizeof heap / sizeof *heap);
    return block;
}

static void release(void *block) { (void)block; }
void rvx_count_alloc(Pkg *p, u32 bytes) { (void)p, (void)bytes; }
void rvx_count_free(Pkg *p, u32 bytes) { (void)p, (void)bytes; }
void rvx_alarms_flush(void) {}
void rvx_log_refresh(Pkg *p) { (void)p; }
int rvx_log_drain(Pkg *p) { (void)p; return OK; }
u32 rvx_enter(const Pkg *p) { (void)p; return 0; }
void rvx_leave(u32 outer) { (void)outer; }
int rvx_package_lists(const Pkg *p, struct rvx_lists *lists)
{
    (void)p, (void)lists;
    return NOT_FOUND;
}
void rvx_setting_updated(Pkg *p, uint16_t key) { (void)p, (void)key; }
void rvx_menus_settings_reset(void) {}
void rvx_reset_startup(void) {}
void rvx_events_deliver(void) {}
void rvx_files_save(Pkg *p, const struct rvx_module *m) { (void)p, (void)m; }
int rvx_on_ui_task(void) { return 1; }
const struct rvx_trial_calls *rvx_trial_library(int load) { (void)load; return NULL; }
int rvx_file_list(Pkg *p, const char *f, ListFn visit, void *c)
{
    (void)p, (void)f, (void)visit, (void)c;
    return NOT_FOUND;
}

/* The name is all that tells the packages' files apart here. */
int rvx_file_open(Pkg *p, const char *name, int mode, File **out)
{
    (void)p;
    struct fake_file *file = fake_find(name, mode == 2);
    *out = (File *)file;
    return file ? OK : NOT_FOUND;
}

int rvx_file_read(Pkg *p, File *f, void *data, u32 bytes, u32 *got)
{
    (void)p;
    return fake_read(f, data, bytes, got) ? NOT_FOUND : OK;
}

int rvx_file_write(Pkg *p, File *f, const void *data, u32 bytes)
{
    (void)p;
    uint32_t count;
    return fake_write(f, data, bytes, &count) ? NOT_FOUND : OK;
}

void rvx_file_close(Pkg *p, File *f)
{
    (void)p;
    fake_close(f);
}

int rvx_file_delete(Pkg *p, const char *name) { (void)p, (void)name; return OK; }
int rvx_folder_list(Pkg *p, const char *folder, ListFn entry, void *arg)
{
    (void)p, (void)folder, (void)entry, (void)arg;
    return OK;
}

int main(void)
{
    static struct rvx_module modules[2];
    static Pkg other = {.modules = modules + 1};
    static Pkg own = {.modules = modules, .next = &other};
    rvx_packages = &own;

    cfw_rvx_flush();
    assert(!rvx_settings_dirty(&own) && !fake_writes);
    assert(rvx_set_int(&own, 1, 7) == OK && rvx_settings_dirty(&own));
    fake_fail_write = 1;
    cfw_rvx_flush();
    /* Another extension's settings do not count. */
    assert(rvx_settings_dirty(&own) && !rvx_settings_dirty(&other) && fake_writes == 1);
    fake_fail_write = 0;
    cfw_rvx_flush();
    assert(!rvx_settings_dirty(&own) && fake_writes == 2);
    cfw_rvx_flush();
    assert(fake_writes == 2);
    return 0;
}
