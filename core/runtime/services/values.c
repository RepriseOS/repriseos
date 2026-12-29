/* SPDX-License-Identifier: GPL-3.0-only */
#include "runtime/internal.h"
#include "runtime/loader/manifest_lists.h"
#include "runtime/loader/package.h"
#include "runtime/runtime.h"
#include "osos.h"
#include "rv_api.h"
#include "rv_debug.h"
#include "reprise.h"

struct rvx_value {
    struct rvx_value *next;
    uint16_t key;
    uint8_t dirty, capacity, type, bytes, data[];
};

static void filename(uint16_t key, char *name)
{
    const char *prefix = ".settings/";
    for (unsigned i = 0; i < 10; i++)
        name[i] = prefix[i];
    name[14] = 0;
    for (unsigned i = 0; i < 4; i++) {
        name[13 - i] = "0123456789abcdef"[key & 15];
        key >>= 4;
    }
}

static struct rvx_value *find(Pkg *p, uint16_t key)
{
    struct rvx_value *v = p->settings;
    while (v && v->key != key)
        v = v->next;
    return v;
}

static int open_record(Pkg *p, uint16_t key, File **f)
{
    char name[15];
    filename(key, name);
    return rvx_file_open(p, name, RV_FILE_READ, f) == OK;
}

/* Adds the record of `key` with the value in `f`, or an empty one without a
 * file, and closes the file. */
static struct rvx_value *add(Pkg *p, uint16_t key, File *f)
{
    uint8_t header[2] = {0, 0};
    u32 got;
    if (f && (rvx_file_read(p, f, header, sizeof header, &got) != OK ||
              got != sizeof header))
        header[0] = header[1] = 0;
    unsigned capacity = header[1] < sizeof(int32_t) ? sizeof(int32_t) : header[1];
    struct rvx_value *v =
        osos_import_alloc(offsetof(struct rvx_value, data) + capacity);
    if (v) {
        rvx_count_alloc(p, offsetof(struct rvx_value, data) + capacity);
        v->key = key;
        v->capacity = capacity;
        v->type = header[0];
        if (f && header[1] && rvx_file_read(p, f, v->data, header[1], &got) == OK &&
            got == header[1])
            v->bytes = header[1];
        v->next = p->settings;
        p->settings = v;
    }
    if (f)
        rvx_file_close(p, f);
    return v;
}

/* The record of `key`. After rvx_settings_load a key without one had no file
 * at the start: the result is NULL then, or an empty record with `create`. */
static struct rvx_value *value(Pkg *p, uint16_t key, int create)
{
    if (!key || key == 0xffff)
        return NULL;
    struct rvx_value *v = find(p, key);
    if (v || (p->settings_loaded && !create))
        return v;
    File *f = NULL;
    if (!p->settings_loaded)
        open_record(p, key, &f);
    return add(p, key, f);
}

/* The key a file in the settings folder is named after, 0 for another file. */
static uint16_t record_key(const char *name, int folder)
{
    if (folder || !name)
        return 0;
    unsigned key = 0;
    for (unsigned i = 0; i < 4; i++) {
        unsigned c = (unsigned char)name[i];
        if (c >= '0' && c <= '9')
            c -= '0';
        else if ((c | 32) >= 'a' && (c | 32) <= 'f')
            c = (c | 32) - 'a' + 10;
        else
            return 0;
        key = (key << 4) | c;
    }
    return name[4] || key == 0xffff ? 0 : (uint16_t)key;
}

/* For rvx_file_list. */
static int load_record(const char *name, int folder, void *arg)
{
    Pkg *p = arg;
    uint16_t key = record_key(name, folder);
    File *f;
    if (!key || find(p, key))
        return 1;
    if (!open_record(p, key, &f) || !add(p, key, f))
        p->settings_loaded = 0;
    return 1;
}

/* Reads every stored setting at the start. A later read may run on the UI
 * task, where opening a file, even a missing one, waits for a sleeping hard
 * disk to spin up. A file that fails to open or finds no memory leaves the
 * package reading its files on demand. */
void rvx_settings_load(Pkg *p)
{
    if (p->settings_loaded)
        return;
    p->settings_loaded = 1;
    rvx_file_list(p, ".settings", load_record, p);
}

u32 rvx_read_setting(Pkg *p, uint16_t key, void *out, u32 cap)
{
    const struct rvx_value *v = value(p, key, 0);
    if (!v || !out)
        return 0;
    u32 n = cap < v->bytes ? cap : v->bytes;
    for (u32 i = 0; i < n; i++)
        ((uint8_t *)out)[i] = v->data[i];
    return n;
}

static int store(Pkg *p, uint16_t key, uint8_t type, const void *data, u32 n)
{
    if (!key || key == 0xffff || type < 1 || type > 4 || n > 255 || (n && !data))
        return BAD_ARGUMENT;
    struct rvx_value *v = value(p, key, 1);
    if (!v)
        return NO_MEMORY;
    if (n > v->capacity) {
        struct rvx_value *larger =
            osos_import_alloc(offsetof(struct rvx_value, data) + n);
        if (!larger)
            return NO_MEMORY;
        rvx_count_alloc(p, offsetof(struct rvx_value, data) + n);
        larger->key = key;
        larger->capacity = n;
        struct rvx_value **link = &p->settings;
        while (*link != v)
            link = &(*link)->next;
        larger->next = v->next;
        *link = larger;
        rvx_count_free(p, offsetof(struct rvx_value, data) + v->capacity);
        osos_import_free(v);
        v = larger;
    }
    const uint8_t *src = data;
    int same = v->type == type && v->bytes == n;
    for (unsigned i = 0; i < n; i++) {
        same &= v->data[i] == src[i];
        v->data[i] = src[i];
    }
    if (same)
        return OK;
    v->type = type;
    v->bytes = n;
    v->dirty = 1;
    if (key == RV_SETTING_KEY_LOGGING)
        rvx_log_refresh(p);
    if (key == RV_SETTING_KEY_SMOOTH_MOTION)
        rvx_smooth_motion_refresh(p);
    /* Screens and menus show the new value before the extension hears of it. */
    rvx_setting_updated(p, key);
    const struct rvx_descriptor *d = p->modules[0].desc;
    if (d && d->changed) {
        u32 outer = rvx_enter(p);
        d->changed(key);
        rvx_leave(outer);
    }
    rvx_menus_ask(p);
    return OK;
}

const struct rvx_setting *rvx_declaration(Pkg *p, uint16_t key)
{
    const struct rvx_descriptor *d = p->modules[0].desc;
    if (d)
        for (unsigned i = 0; i < d->setting_count; i++)
            if (d->settings[i].key == key)
                return d->settings + i;
    return NULL;
}

/* The switches belong to the core: an extension reads them only. */
int rvx_write_setting(Pkg *p, uint16_t key, uint8_t type, const void *data, u32 n)
{
    return key == RV_SETTING_KEY_LOGGING || key == RV_SETTING_KEY_SMOOTH_MOTION
               ? BAD_ARGUMENT
               : store(p, key, type, data, n);
}

/* The switches of an extension that Settings > Extensions keeps as settings. */
static const uint16_t switch_keys[] = {RV_SETTING_KEY_LOGGING, RV_SETTING_KEY_SMOOTH_MOTION};
enum { SWITCH_LOGGING, SWITCH_SMOOTH_MOTION, SWITCHES };

static int set_switch(Pkg *p, unsigned i, int on)
{
    int32_t n = on != 0;
    int result = store(p, switch_keys[i], RV_SETTING_TYPE_BOOL, &n, sizeof n);
    if (result == OK) {
        u32 s = rvx_lock();
        p->switches_unsaved |= 1u << i;
        rvx_unlock(s);
        rvx_save_soon();
    }
    return result;
}

int rvx_set_logging(Pkg *p, int on)
{
    return rvx_declaration(p, RV_SETTING_KEY_LOGGING) ? set_switch(p, SWITCH_LOGGING, on)
                                                      : NOT_FOUND;
}

int rvx_set_smooth_motion(Pkg *p, int on)
{
    return p->smooth_motion ? set_switch(p, SWITCH_SMOOTH_MOTION, on) : NOT_FOUND;
}

void rvx_smooth_motion_refresh(Pkg *p)
{
    struct rvx_lists lists;
    rvx_package_lists(p, &lists);
    p->smooth_motion = REPRISE_SWITCH_NONE;
    if (!rvx_lists_can(&lists, RVX_CAPABILITY_SMOOTH_MOTION))
        return;
    /* The stored value only: a declared fallback cannot turn it on. */
    const struct rvx_value *v = value(p, RV_SETTING_KEY_SMOOTH_MOTION, 0);
    p->smooth_motion =
        v && v->bytes && v->data[0] ? REPRISE_SWITCH_ON : REPRISE_SWITCH_OFF;
}

/* Writes switch `i` of `p` when it changed, on the file task. The UI task may
 * add or change records meanwhile, so the record is copied under the lock. */
static void save_switch(Pkg *p, unsigned i)
{
    uint8_t record[2 + sizeof(int32_t)];
    char name[15];
    File *f;
    u32 s = rvx_lock();
    struct rvx_value *v = p->switches_unsaved & 1u << i ? find(p, switch_keys[i]) : NULL;
    int unsaved = v && v->dirty && v->bytes == sizeof(int32_t);
    p->switches_unsaved &= ~(1u << i);
    if (unsaved) {
        for (unsigned k = 0; k < sizeof record; k++)
            record[k] = ((uint8_t *)v)[offsetof(struct rvx_value, type) + k];
        v->dirty = 0;
    }
    rvx_unlock(s);
    if (!unsaved)
        return;
    filename(switch_keys[i], name);
    int saved = 0;
    if (rvx_file_open(p, name, RV_FILE_WRITE, &f) == OK) {
        saved = rvx_file_write(p, f, record, sizeof record) == OK;
        rvx_file_close(p, f);
    }
    if (saved)
        return;
    /* The next flush tries again. */
    s = rvx_lock();
    v = find(p, switch_keys[i]);
    if (v)
        v->dirty = 1;
    rvx_unlock(s);
}

void rvx_switches_save(void)
{
    for (Pkg *p = rvx_packages; p; p = p->next)
        for (unsigned i = 0; i < SWITCHES; i++)
            save_switch(p, i);
}

/* A stored int or bool of four bytes, else the declared fallback. */
int32_t rvx_get_int(Pkg *p, uint16_t key)
{
    const struct rvx_value *v = value(p, key, 0);
    int32_t n;
    if (v && (v->type == RV_SETTING_TYPE_INT || v->type == RV_SETTING_TYPE_BOOL) &&
        v->bytes == sizeof n) {
        uint8_t *to = (uint8_t *)&n;
        for (unsigned i = 0; i < sizeof n; i++)
            to[i] = v->data[i];
        return n;
    }
    const struct rvx_setting *s = rvx_declaration(p, key);
    return s ? s->fallback : 0;
}

/* Clamped to the declared range; a multi-choice keeps the bits its maximum
 * names. Stored as an int whatever the declared type. */
int rvx_set_int(Pkg *p, uint16_t key, int32_t n)
{
    const struct rvx_setting *s = rvx_declaration(p, key);
    if (s && s->screen == RV_SCREEN_KIND_MULTI_CHOICE)
        n = (int32_t)((u32)n & (u32)s->maximum);
    else if (s && n < s->minimum)
        n = s->minimum;
    else if (s && n > s->maximum)
        n = s->maximum;
    return rvx_write_setting(p, key, RV_SETTING_TYPE_INT, &n, sizeof n);
}

int rvx_settings_dirty(const Pkg *p)
{
    for (const struct rvx_value *v = p->settings; v; v = v->next)
        if (v->dirty)
            return 1;
    return 0;
}

void rvx_flush(void)
{
    const struct rvx_trial_calls *trial = rvx_trial_library(0);
    if (trial)
        trial->saved();
    /* Apple's save for an event of the player runs on the player's task. The
     * callbacks of extensions belong to the UI task: what waits there goes with
     * the next save or once the disk runs. */
    if (rvx_on_ui_task()) {
        rvx_events_deliver();
        rvx_files_save(NULL, NULL);
    }
    rvx_settings_flush();
}

void rvx_settings_flush(void)
{
    rvx_finish_saves();
    rvx_alarms_flush();
    for (Pkg *p = rvx_packages; p; p = p->next) {
        if (p->log)
            rvx_log_drain(p);
        for (struct rvx_value *v = p->settings; v; v = v->next) {
            if (!v->dirty)
                continue;
            char name[15];
            filename(v->key, name);
            File *f;
            rvx_trace(RV_TRACE_KIND_FLUSH_BEGIN, 2 + v->bytes);
            if (rvx_file_open(p, name, RV_FILE_WRITE, &f) == OK) {
                if (rvx_file_write(p, f, &v->type, 2 + v->bytes) == OK)
                    v->dirty = 0;
                rvx_file_close(p, f);
            }
            rvx_trace(RV_TRACE_KIND_FLUSH_END, !v->dirty);
        }
    }
}

/* For rvx_file_list. The reset deletes the file of every record. */
static int reset_record(const char *name, int folder, void *arg)
{
    uint16_t key = record_key(name, folder);
    if (key && !find(arg, key))
        add(arg, key, NULL);
    return 1;
}

/* Reset All Settings empties every package's settings, started or not; menus
 * then show the rows and values the fallbacks give. */
void rvx_reset(void)
{
    rvx_reset_startup();
    for (Pkg *p = rvx_packages; p; p = p->next) {
        rvx_file_list(p, ".settings", reset_record, p);
        while (p->settings) {
            struct rvx_value *v = p->settings;
            char name[15];
            filename(v->key, name);
            rvx_file_delete(p, name);
            p->settings = v->next;
            rvx_count_free(p, offsetof(struct rvx_value, data) + v->capacity);
            osos_import_free(v);
        }
    }
    rvx_menus_settings_reset();
    for (Pkg *p = rvx_packages; p; p = p->next) {
        if (p->state == 2) {
            rvx_log_refresh(p);
            rvx_smooth_motion_refresh(p);
        }
        const struct rvx_descriptor *d = p->state == 2 ? p->modules[0].desc : NULL;
        if (d && d->changed) {
            u32 outer = rvx_enter(p);
            d->changed(0xffff);
            rvx_leave(outer);
        }
    }
    rvx_menus_ask(NULL);
}
