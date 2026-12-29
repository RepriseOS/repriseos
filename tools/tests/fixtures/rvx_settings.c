/* SPDX-License-Identifier: GPL-3.0-only */

/* The extensions' settings (values.c) on a volume that counts its opens. */

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
/* The runtime's layout assertions assume 32-bit pointers. */
#define _Static_assert(...)
#include "../../../core/runtime/internal.h"
#include "../../../core/runtime/runtime.h"
#include "../../../core/runtime/loader/package.h"
#include "../../../core/apple/osos.h"
#include "../../../rvx-sdk/rv_api.h"
#include "../../../rvx-sdk/rv_debug.h"
#undef _Static_assert

struct fake {
    char name[32];
    uint8_t data[260];
    u32 size;
    int exists;
};

/* What a File * points to here. */
struct handle {
    struct fake *file;
    u32 pos;
};

static struct fake files[16];
static unsigned opens, lists, blocks, fail_alloc, fail_open, fail_write, writes;
static int32_t counted;
static uint16_t changed_key;

static struct fake *lookup(const char *name)
{
    for (unsigned i = 0; i < 16; i++)
        if (files[i].exists && !strcasecmp(files[i].name, name))
            return files + i;
    return NULL;
}

static struct fake *put(const char *name, uint8_t type, const void *data, uint8_t bytes)
{
    struct fake *f = lookup(name);
    for (unsigned i = 0; !f; i++) {
        assert(i < 16);
        if (!files[i].exists)
            f = files + i;
    }
    strcpy(f->name, name);
    f->data[0] = type;
    f->data[1] = bytes;
    memcpy(f->data + 2, data, bytes);
    f->size = 2u + bytes;
    f->exists = 1;
    return f;
}

int rvx_file_open(Pkg *p, const char *name, int mode, File **out)
{
    (void)p;
    opens++;
    *out = NULL;
    if (fail_open && !--fail_open)
        return NO_MEMORY;
    struct fake *f = lookup(name);
    if (!f && mode == RV_FILE_WRITE)
        f = put(name, 0, "", 0);
    if (!f)
        return NOT_FOUND;
    struct handle *h = calloc(1, sizeof *h);
    h->file = f;
    *out = (File *)h;
    return OK;
}

int rvx_file_read(Pkg *p, File *f, void *out, u32 bytes, u32 *got)
{
    (void)p;
    struct handle *h = (struct handle *)f;
    u32 left = h->file->size - h->pos;
    *got = bytes < left ? bytes : left;
    memcpy(out, h->file->data + h->pos, *got);
    h->pos += *got;
    return OK;
}

int rvx_file_write(Pkg *p, File *f, const void *data, u32 bytes)
{
    (void)p;
    struct handle *h = (struct handle *)f;
    writes++;
    if (fail_write)
        return RV_DISK_ERROR;
    memcpy(h->file->data + h->pos, data, bytes);
    h->pos += bytes;
    if (h->file->size < h->pos)
        h->file->size = h->pos;
    return OK;
}

void rvx_file_close(Pkg *p, File *f)
{
    (void)p;
    free(f);
}

int rvx_file_delete(Pkg *p, const char *name)
{
    (void)p;
    struct fake *f = lookup(name);
    if (!f)
        return NOT_FOUND;
    f->exists = 0;
    return OK;
}

int rvx_file_list(Pkg *p, const char *name, ListFn each, void *arg)
{
    (void)p;
    assert(!strcmp(name, ".settings"));
    lists++;
    each("0009", 1, arg); /* a folder */
    each("._0004", 0, arg);
    for (unsigned i = 0; i < 16; i++)
        if (files[i].exists)
            each(files[i].name + strlen(".settings/"), 0, arg);
    return OK;
}

static void *fake_alloc(size_t bytes)
{
    if (fail_alloc && !--fail_alloc)
        return NULL;
    blocks++;
    return calloc(1, bytes);
}

static void fake_free(void *block)
{
    blocks--;
    free(block);
}

#define osos_import_alloc fake_alloc
#define osos_import_free fake_free

Pkg *rvx_packages;

void rvx_count_alloc(Pkg *p, u32 bytes)
{
    (void)p;
    counted += (int32_t)bytes;
}

void rvx_count_free(Pkg *p, u32 bytes)
{
    (void)p;
    counted -= (int32_t)bytes;
}

u32 rvx_enter(const Pkg *p)
{
    (void)p;
    return 0;
}

void rvx_leave(u32 outer)
{
    (void)outer;
}

void rvx_log_refresh(Pkg *p)
{
    (void)p;
}

int rvx_log_drain(Pkg *p)
{
    (void)p;
    return OK;
}

void rvx_setting_updated(Pkg *p, uint16_t key)
{
    (void)p;
    (void)key;
}

void rvx_alarms_flush(void)
{
}

void rvx_reset_startup(void)
{
}

/* `available` reads what setting_changed built. */
static unsigned asked, asked_after;
void rvx_menus_ask(Pkg *p) { (void)p, asked++, asked_after = changed_key; }
void rvx_menus_settings_reset(void)
{
}

int rvx_package_lists(const Pkg *p, struct rvx_lists *lists)
{
    (void)p, (void)lists;
    return NOT_FOUND;
}

void rvx_files_save(Pkg *p, const struct rvx_module *m)
{
    (void)p, (void)m;
}

void rvx_events_deliver(void)
{
}

int rvx_on_ui_task(void)
{
    return 1;
}

const struct rvx_trial_calls *rvx_trial_library(int load)
{
    (void)load;
    return NULL;
}

#undef rvx_trace
#define rvx_trace(...) ((void)0)

#include "../../../core/runtime/services/values.c"

u32 rvx_lock(void)
{
    return 0;
}

void rvx_unlock(u32 s)
{
    (void)s;
}

static int saves_wanted;

void rvx_save_soon(void)
{
    saves_wanted = 1;
}

int rvx_finish_saves(void)
{
    if (saves_wanted)
        rvx_switches_save();
    saves_wanted = 0;
    return 1;
}

static void changed(uint16_t key)
{
    changed_key = key;
}

static const struct rvx_setting declared[] = {
    {.key = 4, .type = RV_SETTING_TYPE_INT, .fallback = 3, .maximum = 9},
    {.key = RV_SETTING_KEY_LOGGING, .type = RV_SETTING_TYPE_BOOL, .maximum = 1},
    {.key = 0xab, .type = RV_SETTING_TYPE_INT, .fallback = 1, .maximum = 9},
};
static const struct rvx_descriptor descriptor = {
    .settings = declared, .setting_count = 3, .changed = changed};
static struct rvx_module module = {.desc = &descriptor};

/* A package as after a boot, with an empty memory. */
static Pkg *boot(void)
{
    Pkg *p = rvx_packages;
    while (p && p->settings) {
        struct rvx_value *v = p->settings;
        p->settings = v->next;
        fake_free(v);
    }
    free(p);
    p = calloc(1, sizeof *p + 1);
    p->modules = &module;
    p->state = 2;
    rvx_packages = p;
    opens = lists = 0;
    counted = 0;
    assert(!blocks);
    return p;
}

int main(void)
{
    int32_t n = 7;
    uint8_t blob[200], back[200];
    memset(blob, 0x5a, sizeof blob);

    /* Without files a started package answers from memory, with no record. */
    Pkg *p = boot();
    rvx_settings_load(p);
    assert(!opens);
    assert(rvx_get_int(p, 4) == 3 && rvx_get_int(p, 0xab) == 1);
    assert(!rvx_read_setting(p, 0x77, back, sizeof back));
    assert(!opens && !blocks && !counted);

    /* A first write makes the record; the flush makes its file. */
    asked = 0;
    assert(rvx_set_int(p, 4, 6) == OK && changed_key == 4);
    assert(asked == 1 && asked_after == 4);
    assert(!opens && rvx_get_int(p, 4) == 6);
    assert(rvx_write_setting(p, 0x77, 4, blob, sizeof blob) == OK);
    rvx_flush();
    assert(opens == 2 && lookup(".settings/0004") && lookup(".settings/0077"));
    rvx_settings_load(p);
    assert(lists == 1);

    /* A setting the disk refuses stays unwritten until a later save writes it. It
     * counts for its own extension alone. */
    static Pkg other;
    writes = 0;
    assert(!rvx_settings_dirty(p));
    assert(rvx_set_int(p, 4, 5) == OK && rvx_settings_dirty(p));
    fail_write = 1;
    rvx_flush();
    assert(rvx_settings_dirty(p) && !rvx_settings_dirty(&other) && writes == 1);
    fail_write = 0;
    rvx_flush();
    assert(!rvx_settings_dirty(p) && writes == 2);
    assert(rvx_set_int(p, 4, 6) == OK);
    rvx_flush();
    rvx_flush();
    assert(writes == 3);
    /* The Logging switch moves before its file, which takes no other record along. */
    p = boot();
    rvx_settings_load(p);
    opens = 0;
    assert(rvx_set_int(p, 4, 5) == OK && rvx_set_logging(p, 1) == OK);
    assert(!opens && rvx_get_int(p, RV_SETTING_KEY_LOGGING) == 1);
    char log_name[15];
    filename(RV_SETTING_KEY_LOGGING, log_name);
    rvx_finish_saves();
    assert(opens == 1 && lookup(log_name) && lookup(log_name)->data[2] == 1);
    rvx_flush();
    assert(opens == 2);
    assert(rvx_set_int(p, 4, 6) == OK);
    rvx_flush();
    lookup(log_name)->exists = 0;
    /* So does the Smooth Motion switch. */
    char motion_name[15];
    filename(RV_SETTING_KEY_SMOOTH_MOTION, motion_name);
    p->smooth_motion = REPRISE_SWITCH_OFF;
    opens = 0;
    assert(rvx_set_smooth_motion(p, 1) == OK && !opens);
    rvx_finish_saves();
    assert(opens == 1 && lookup(motion_name) && lookup(motion_name)->data[2] == 1);
    lookup(motion_name)->exists = 0;
    p = boot();
    lists = 1;

    /* Stored values come back at the start; later reads open nothing. */
    put(".settings/00AB", RV_SETTING_TYPE_INT, &n, sizeof n);
    p = boot();
    rvx_settings_load(p);
    assert(opens == 3 && blocks == 3);
    opens = 0;
    assert(rvx_get_int(p, 4) == 6 && rvx_get_int(p, 0xab) == 7);
    assert(rvx_read_setting(p, 0x77, back, sizeof back) == sizeof back);
    assert(!memcmp(blob, back, sizeof back) && !opens);

    /* A record that found no memory at the start is read when asked for. */
    p = boot();
    fail_alloc = 2;
    rvx_settings_load(p);
    assert(!fail_alloc && !p->settings_loaded);
    assert(rvx_get_int(p, 4) == 6 && rvx_get_int(p, 0xab) == 7);
    assert(rvx_read_setting(p, 0x77, back, sizeof back) == sizeof back);

    /* So is one whose file failed to open. */
    p = boot();
    fail_open = 2;
    rvx_settings_load(p);
    assert(!fail_open && !p->settings_loaded && blocks == 2);
    assert(rvx_get_int(p, 4) == 6 && rvx_get_int(p, 0xab) == 7);
    assert(rvx_read_setting(p, 0x77, back, sizeof back) == sizeof back);

    /* A package before its start reads a setting on demand. */
    p = boot();
    assert(rvx_get_int(p, 4) == 6 && opens == 1 && !lists);

    /* Reset All Settings deletes the files of a package before its start. */
    p = boot();
    p->state = 0;
    put(".settings/0012", RV_SETTING_TYPE_INT, &n, sizeof n);
    rvx_reset();
    assert(!lookup(".settings/0004") && !lookup(".settings/0012") && !opens && !blocks);

    /* It also deletes one added after the start. */
    put(".settings/0004", RV_SETTING_TYPE_INT, &n, sizeof n);
    p = boot();
    rvx_settings_load(p);
    put(".settings/0012", RV_SETTING_TYPE_INT, &n, sizeof n);
    rvx_reset();
    for (unsigned i = 0; i < 16; i++)
        assert(!files[i].exists);
    assert(!blocks && !counted && changed_key == 0xffff);
    assert(asked_after == 0xffff);
    opens = 0;
    assert(rvx_get_int(p, 4) == 3 && !opens);

    boot();
    free(rvx_packages);
    puts("settings passed");
    return 0;
}
