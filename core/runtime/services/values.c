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

static struct rvx_value *value(Pkg *p, uint16_t key)
{
    if (!key || key == 0xffff)
        return NULL;
    struct rvx_value *v = p->settings;
    while (v && v->key != key)
        v = v->next;
    if (v)
        return v;
    char name[15];
    filename(key, name);
    File *f = NULL;
    uint8_t header[2] = {0, 0};
    u32 got;
    if (rvx_file_open(p, name, RV_FILE_READ, &f) == OK &&
        (rvx_file_read(p, f, header, sizeof header, &got) != OK ||
         got != sizeof header))
        header[0] = header[1] = 0;
    unsigned capacity = header[1] < sizeof(int32_t) ? sizeof(int32_t) : header[1];
    v = osos_import_alloc(offsetof(struct rvx_value, data) + capacity);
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

u32 rvx_read_setting(Pkg *p, uint16_t key, void *out, u32 cap)
{
    const struct rvx_value *v = value(p, key);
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
    struct rvx_value *v = value(p, key);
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

static int set_switch(Pkg *p, uint16_t key, int on)
{
    int32_t n = on != 0;
    int result = store(p, key, RV_SETTING_TYPE_BOOL, &n, sizeof n);
    if (result == OK)
        rvx_settings_flush();
    return result;
}

int rvx_set_logging(Pkg *p, int on)
{
    return rvx_declaration(p, RV_SETTING_KEY_LOGGING)
               ? set_switch(p, RV_SETTING_KEY_LOGGING, on)
               : NOT_FOUND;
}

int rvx_set_smooth_motion(Pkg *p, int on)
{
    return p->smooth_motion ? set_switch(p, RV_SETTING_KEY_SMOOTH_MOTION, on)
                            : NOT_FOUND;
}

void rvx_smooth_motion_refresh(Pkg *p)
{
    struct rvx_lists lists;
    rvx_package_lists(p, &lists);
    p->smooth_motion = REPRISE_SWITCH_NONE;
    if (!rvx_lists_can(&lists, RVX_CAPABILITY_SMOOTH_MOTION))
        return;
    /* The stored value only: a declared fallback cannot turn it on. */
    const struct rvx_value *v = value(p, RV_SETTING_KEY_SMOOTH_MOTION);
    p->smooth_motion =
        v && v->bytes && v->data[0] ? REPRISE_SWITCH_ON : REPRISE_SWITCH_OFF;
}

/* A stored int or bool of four bytes, else the declared fallback. */
int32_t rvx_get_int(Pkg *p, uint16_t key)
{
    const struct rvx_value *v = value(p, key);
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

void cfw_rvx_flush(void)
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

int rvx_settings_flush(void)
{
    int result = OK;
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
            if (v->dirty)
                result = RV_DISK_ERROR;
            rvx_trace(RV_TRACE_KIND_FLUSH_END, !v->dirty);
        }
    }
    return result;
}

/* For rvx_file_list. */
static int reset_record(const char *name, int folder, void *arg)
{
    if (folder || !name)
        return 1;
    unsigned key = 0;
    for (unsigned i = 0; i < 4; i++) {
        unsigned c = (unsigned char)name[i];
        if (c >= '0' && c <= '9')
            c -= '0';
        else if ((c | 32) >= 'a' && (c | 32) <= 'f')
            c = (c | 32) - 'a' + 10;
        else
            return 1;
        key = (key << 4) | c;
    }
    if (!name[4])
        value(arg, key);
    return 1;
}

/* Reset All Settings empties every package's settings, started or not; menus
 * then show the rows and values the fallbacks give. */
void cfw_rvx_reset(void)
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
}
