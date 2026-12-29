/* SPDX-License-Identifier: GPL-3.0-only */
#include "runtime/internal.h"
#include "rv_api.h"
#include "runtime/runtime.h"
#include "resident/string_equal.h"
#include "osos.h"
#include "resident/settings/store.h"
#include "reprise.h"
#include "osos-2.0.5.h"

#define DIRECTORY "Reprise\\Data\\Core"
#define PRIMARY DIRECTORY "\\Extensions"
#define BACKUP PRIMARY ".bak"

/* One CFWP record, OFF1, containing consecutive NUL-terminated manifest
 * ids. Keep ids of absent packages so reinstalling preserves the choice. */
enum { WORDS = 1024, OFF1 = 0x3146464f };

struct startup {
    u32 header[4], key, size;
    char ids[WORDS * 4 - 24];
};

static int ordinary(const Pkg *p)
{
    return p && p->manifest && !(p->manifest->flags & RVX_MANIFEST_LIBRARY) &&
           !reprise_string_equal(p->id, RVX_MANAGER_ID);
}

/* 1 for a valid list, 0 for invalid contents, -1 when no file can be read.
 * A valid backup still counts after a read error on the primary; saving then
 * fails in reprise_records_save. */
static int read_startup(struct startup *s)
{
    int status = reprise_records_load(PRIMARY, BACKUP, s->header, WORDS);
    if ((status & REPRISE_RECORDS_BLOCKED) && (status & REPRISE_RECORDS_EMPTY))
        return -1;
    if (s->header[2] == 16) {
        s->key = OFF1;
        s->size = 0;
        return 1;
    }
    if (s->key != OFF1 || s->size > sizeof s->ids ||
        s->header[2] != 24 + ((s->size + 3) & ~3u))
        return 0;
    unsigned len = 0;
    for (u32 i = 0; i < s->size; i++) {
        char c = s->ids[i];
        if (!c) {
            if (!len)
                return 0;
            len = 0;
        } else if ((c >= 'a' && c <= 'z') ||
                   (len && ((c >= '0' && c <= '9') || c == '-' || c == '_'))) {
            if (++len > 32)
                return 0;
        } else
            return 0;
    }
    return !len;
}

static u32 locate(const struct startup *s, const char *id)
{
    for (u32 i = 0; i < s->size;) {
        if (reprise_string_equal(s->ids + i, id))
            return i;
        while (s->ids[i++]) {
        }
    }
    return s->size;
}

/* With `waiting`, a switch whose save has yet to run keeps its state. */
static void publish(const struct startup *s, int waiting)
{
    for (Pkg *p = rvx_packages; p; p = p->next) {
        uint8_t disabled = ordinary(p) && locate(s, p->id) < s->size;
        if (!waiting || p->disabled == p->saved_disabled)
            p->disabled = disabled;
        p->saved_disabled = disabled;
    }
}

/* After disk mode the volumes are back and the file task is still held. */
void rvx_refresh_startup(void)
{
    if (!rvx_packages)
        return;
    int waiting = !rvx_finish_saves();
    /* No computer had the disk, and the file task may write the file now. */
    if (waiting && !rvx_files_held())
        return;
    struct startup *s = osos_import_alloc(sizeof *s);
    if (s) {
        if (read_startup(s) > 0)
            publish(s, waiting);
        osos_import_free(s);
    }
    /* A restart may follow before the file task runs again. */
    if (waiting)
        rvx_startup_save();
}

/* Puts `p` on the list or takes it off. 1 for a change, 0 for none, -1 when
 * the list is full. */
static int list(struct startup *s, const Pkg *p, int disabled)
{
    u32 pos = locate(s, p->id);
    u32 n = 1;
    if (disabled == (pos < s->size))
        return 0;
    while (p->id[n - 1])
        n++;
    if (!disabled) {
        s->size -= n;
        for (u32 i = pos; i < s->size; i++)
            s->ids[i] = s->ids[i + n];
        return 1;
    }
    if (n > sizeof s->ids - s->size)
        return -1;
    for (u32 i = 0; i < n; i++)
        s->ids[s->size++] = p->id[i];
    return 1;
}

/* Writes the switches that differ from the file, or an empty list with
 * `clear`. */
static int save(int clear)
{
    struct startup *s = osos_import_alloc(2 * sizeof *s);
    if (!s)
        return NO_MEMORY;
    int result = CONFLICT;
    int valid = read_startup(s);
    if (valid < 0)
        goto done;
    /* Invalid contents start over from an empty list, so a toggle or a reset
     * repairs the file. */
    if (!valid) {
        s->key = OFF1;
        s->size = 0;
    }
    int changed = !valid;
    if (clear) {
        changed |= s->size != 0;
        s->size = 0;
    }
    for (Pkg *p = rvx_packages; p && !clear; p = p->next) {
        uint8_t disabled = p->disabled;
        p->startup_tried = ordinary(p) && disabled != p->saved_disabled;
        if (!p->startup_tried)
            continue;
        int listed = list(s, p, disabled);
        if (listed < 0) {
            result = NO_MEMORY;
            goto done;
        }
        changed |= listed;
    }
    if (changed) {
        for (u32 i = s->size; i & 3; i++)
            s->ids[i] = 0;
        s->header[2] = 24 + ((s->size + 3) & ~3u);
        ((int (*)(const char *, u32))ADDR_Directory_CreateWithParents)(
            "/Reprise/Data/Core", 0);
        if (!reprise_records_save(PRIMARY, BACKUP, s->header, s[1].header, WORDS))
            goto done;
    }
    /* A switch the listener moved during the write differs from the file
     * again, and its own request saves it. */
    for (Pkg *p = rvx_packages; p; p = p->next)
        p->saved_disabled = ordinary(p) && locate(s, p->id) < s->size;
    result = OK;
done:
    osos_import_free(s);
    return result;
}

/* A failed write put a switch back since the last change or restart. */
static volatile uint8_t save_failed;

/* After a failed write its switches show what the file holds. One the listener
 * moved during the write keeps its request. */
void rvx_startup_save(void)
{
    const Pkg *p = rvx_packages;
    while (p && p->disabled == p->saved_disabled)
        p = p->next;
    if (!p)
        return;
    for (Pkg *it = rvx_packages; it; it = it->next)
        it->startup_tried = it->disabled != it->saved_disabled;
    if (save(0) == OK)
        return;
    for (Pkg *it = rvx_packages; it; it = it->next)
        if (it->startup_tried && it->disabled != it->saved_disabled) {
            it->disabled = it->saved_disabled;
            save_failed = 1;
        }
}

int rvx_startup_set(Pkg *p, int on)
{
    if (!ordinary(p))
        return BAD_ARGUMENT;
    uint8_t disabled = !on;
    if (p->disabled != disabled) {
        p->disabled = disabled;
        save_failed = 0;
        rvx_save_soon();
    }
    return OK;
}

void rvx_reset_startup(void)
{
    rvx_finish_saves();
    if (save(1) == OK)
        for (Pkg *p = rvx_packages; p; p = p->next)
            p->disabled = 0;
}

int reprise_extension_startup(u32 index)
{
    Pkg *p = rvx_extension_at(index);
    if (!ordinary(p))
        return REPRISE_SWITCH_NONE;
    return p->disabled ? REPRISE_SWITCH_OFF : REPRISE_SWITCH_ON;
}

int reprise_extension_startup_set(u32 index, int state)
{
    Pkg *p = rvx_extension_at(index);
    if (state != REPRISE_SWITCH_OFF && state != REPRISE_SWITCH_ON)
        return BAD_ARGUMENT;
    return rvx_startup_set(p, state == REPRISE_SWITCH_ON);
}

/* A crashed package stays quarantined until it changes, so a restart applies
 * nothing to it. */
static int pending(const Pkg *p)
{
    return ordinary(p) && p->disabled != p->boot_disabled &&
           !(p->state == 3 && p->failure == RVX_FAIL_CRASHED);
}

int reprise_extension_pending(u32 index)
{
    return pending(rvx_extension_at(index));
}

int reprise_restart_pending(void)
{
    for (Pkg *p = rvx_packages; p; p = p->next)
        if (pending(p))
            return 1;
    return 0;
}

int reprise_restart(void)
{
    const struct rvx_trial_calls *trial = rvx_trial_library(0);
    if (!rvx_finish_saves())
        return RV_NOT_READY;
    if (save_failed) {
        save_failed = 0;
        return RV_DISK_ERROR;
    }
    if (reprise_restart_pending()) {
        if (trial)
            trial->restart();
        reprise_restart_device();
    }
    return NOT_FOUND;
}
