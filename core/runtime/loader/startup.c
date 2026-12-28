/* SPDX-License-Identifier: GPL-3.0-only */
#include "runtime/internal.h"
#include "runtime/runtime.h"
#include "resident/cfw.h"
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
           !cfw_string_equal(p->id, RVX_MANAGER_ID);
}

/* 1 for a valid list, 0 for invalid contents, -1 when no file can be read.
 * A valid backup still counts after a read error on the primary; saving then
 * fails in cfw_records_save. */
static int read_startup(struct startup *s)
{
    int status = cfw_records_load(PRIMARY, BACKUP, s->header, WORDS);
    if ((status & CFW_RECORDS_BLOCKED) && (status & CFW_RECORDS_EMPTY))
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
        if (cfw_string_equal(s->ids + i, id))
            return i;
        while (s->ids[i++]) {
        }
    }
    return s->size;
}

static void publish(const struct startup *s)
{
    for (Pkg *p = rvx_packages; p; p = p->next)
        p->disabled = ordinary(p) && locate(s, p->id) < s->size;
}

void cfw_rvx_refresh_startup(void)
{
    if (!rvx_packages)
        return;
    struct startup *s = osos_import_alloc(sizeof *s);
    if (s) {
        if (read_startup(s) > 0)
            publish(s);
        osos_import_free(s);
    }
}

static int save(const Pkg *p, int on)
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
    if (!p) {
        if (!s->size && valid)
            goto saved;
        s->size = 0;
    } else {
        u32 pos = locate(s, p->id);
        u32 n = 1;
        while (p->id[n - 1])
            n++;
        if (on && pos < s->size) {
            s->size -= n;
            for (u32 i = pos; i < s->size; i++)
                s->ids[i] = s->ids[i + n];
        } else if (!on && pos == s->size) {
            if (n > sizeof s->ids - s->size) {
                result = NO_MEMORY;
                goto done;
            }
            for (u32 i = 0; i < n; i++)
                s->ids[s->size++] = p->id[i];
        } else if (valid)
            goto saved;
    }
    for (u32 i = s->size; i & 3; i++)
        s->ids[i] = 0;
    s->header[2] = 24 + ((s->size + 3) & ~3u);
    ((int (*)(const char *, u32))ADDR_Directory_CreateWithParents)("/Reprise/Data/Core",
                                                                   0);
    if (!cfw_records_save(PRIMARY, BACKUP, s->header, s[1].header, WORDS))
        goto done;
saved:
    publish(s);
    result = OK;
done:
    osos_import_free(s);
    return result;
}

int rvx_startup_set(const Pkg *p, int on)
{
    return ordinary(p) ? save(p, on) : BAD_ARGUMENT;
}

void rvx_reset_startup(void)
{
    save(NULL, 1);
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
    if (reprise_restart_pending()) {
        if (trial)
            trial->restart();
        cfw_restart_device();
    }
    return CONFLICT;
}
