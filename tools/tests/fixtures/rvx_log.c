/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
/* The runtime's layout assertions assume 32-bit pointers. */
#define _Static_assert(...)
#include "../../../core/runtime/ui/screen.h"
#include "../../../core/resident/cfw.h"
#include "../../../core/apple/osos.h"
#include "../../../core/runtime/services/directory.h"
#include "../../../rvx-sdk/rv_api.h"
#undef _Static_assert

/* A volume of whole paths; a handle writes at its own position. */
struct fake {
    char path[128];
    char *data;
    uint32_t size;
    int exists;
};

static struct fake files[32];
static int fail_open, folders_made;
static unsigned allocations;
static int declared = 1, enabled = 1;

static struct fake *find(const char *path, int create)
{
    struct fake *free_slot = NULL;
    for (unsigned i = 0; i < 32; i++) {
        if (files[i].exists && !strcmp(files[i].path, path))
            return files + i;
        if (!files[i].exists && !free_slot)
            free_slot = files + i;
    }
    if (!create)
        return NULL;
    assert(free_slot);
    free(free_slot->data);
    memset(free_slot, 0, sizeof *free_slot);
    strcpy(free_slot->path, path);
    free_slot->exists = 1;
    return free_slot;
}

struct handle {
    struct fake *file;
    uint32_t pos;
};

static int fake_open(const struct osos_path *path, uint32_t mode, void **out)
{
    assert(mode == 1 || mode == 2);
    if (fail_open)
        return -1;
    struct fake *f = find(path->text, mode == 2);
    if (!f)
        return -43;
    struct handle *h = calloc(1, sizeof *h);
    h->file = f;
    *out = h;
    return 0;
}

static int fake_size(void *handle, uint32_t *size)
{
    *size = ((struct handle *)handle)->file->size;
    return 0;
}

static int fake_seek(void *handle, uint64_t offset, int origin)
{
    struct handle *h = handle;
    assert(origin == 0 && offset <= h->file->size);
    h->pos = (uint32_t)offset;
    return 0;
}

static int fake_write(void *handle, const void *data, uint32_t bytes, uint32_t *written)
{
    struct handle *h = handle;
    struct fake *f = h->file;
    if (h->pos + bytes > f->size) {
        f->data = realloc(f->data, h->pos + bytes);
        f->size = h->pos + bytes;
    }
    memcpy(f->data + h->pos, data, bytes);
    h->pos += bytes;
    *written = bytes;
    return 0;
}

static void fake_close(void *handle)
{
    free(handle);
}

static int fake_delete(const struct osos_path *path)
{
    struct fake *f = find(path->text, 0);
    if (!f)
        return -43;
    f->exists = 0;
    return 0;
}

static int fake_mkdir(const char *path, uint32_t flags)
{
    assert(!strcmp(path, "/Reprise/Logs/test") && !flags);
    folders_made++;
    return 0;
}

static const char *listing;
static unsigned listed;
static char entry_name[128];

static void fake_dir_init(struct osos_directory_iterator *it, const char *path, int recursive)
{
    (void)it;
    assert(!recursive && !listing);
    listing = path;
    listed = 0;
}

static int fake_dir_next(struct osos_directory_iterator *it,
                         struct osos_native_path_string *entry, uint8_t *is_dir)
{
    (void)it;
    (void)entry;
    size_t n = strlen(listing);
    while (listed < 32) {
        struct fake *f = files + listed++;
        if (f->exists && !strncmp(f->path, listing, n) && f->path[n] == '/') {
            strcpy(entry_name, f->path + n + 1);
            *is_dir = 0;
            return 1;
        }
    }
    return 0;
}

static void fake_dir_destroy(struct osos_directory_iterator *it)
{
    (void)it;
    listing = NULL;
}

static void fake_string_init(struct osos_native_path_string *s)
{
    (void)s;
}

static const char *fake_string_text(struct osos_native_path_string *s)
{
    (void)s;
    return entry_name;
}

static void fake_string_destroy(struct osos_native_path_string *s)
{
    (void)s;
}

static void fake_GameSystem_GetDateTime(uint32_t fields[6])
{
    const uint32_t now[6] = {9, 5, 14, 22, 12, 2026};
    memcpy(fields, now, sizeof now);
}

#define osos_file_open fake_open
#define osos_file_seek fake_seek
#define osos_file_size fake_size
#define osos_file_write fake_write
#define osos_file_close fake_close
#define osos_file_delete fake_delete
#define osos_directory_init fake_dir_init
#define osos_directory_next fake_dir_next
#define osos_directory_destroy fake_dir_destroy
#define osos_path_string_init fake_string_init
#define osos_path_string_text fake_string_text
#define osos_path_string_destroy fake_string_destroy
#undef ADDR_Directory_CreateWithParents
#define ADDR_Directory_CreateWithParents ((uintptr_t)&fake_mkdir)
#undef NATIVE_CALL
#define NATIVE_CALL(name) fake_##name

u32 cfw_rvx_lock(void)
{
    return 0;
}

void cfw_rvx_unlock(u32 state)
{
    (void)state;
}

void *rvx_alloc(Pkg *p, u32 bytes)
{
    (void)p;
    allocations++;
    return calloc(1, bytes);
}

void rvx_free(Pkg *p, void *block)
{
    (void)p;
    free(block);
}

static const struct rvx_setting logging_setting = {.key = RV_SETTING_KEY_LOGGING};

const struct rvx_setting *rvx_declaration(Pkg *p, uint16_t key)
{
    (void)p;
    return declared && key == RV_SETTING_KEY_LOGGING ? &logging_setting : NULL;
}

int32_t rvx_get_int(Pkg *p, uint16_t key)
{
    (void)p;
    assert(key == RV_SETTING_KEY_LOGGING);
    return enabled;
}

uint32_t rv_vformat(char *out, uint32_t capacity, const char *format, va_list args)
{
    int n = vsnprintf(out, capacity, format, args);
    return n < 0 ? 0 : (uint32_t)n < capacity ? (uint32_t)n : capacity - 1;
}

#include "../../../core/runtime/libraries/log/log.c"

static unsigned library_loads;

const struct rvx_log_calls *rvx_log_library(int load)
{
    library_loads += load && !library_loads;
    return library_loads ? &rvx_log_calls : NULL;
}

#include "../../../core/runtime/services/log.c"

#define H(p) ((rv_extension_handle)(p))

static Pkg *make(void)
{
    static struct rvx_manifest manifest;
    static const char strings[] = "1.2.3";
    Pkg *p = calloc(1, sizeof *p + 1);
    strcpy(p->id, "test");
    manifest.strings = sizeof strings;
    manifest.text[3] = 0;
    p->manifest = &manifest;
    p->strings = strings;
    rvx_log_refresh(p);
    return p;
}

static void destroy(Pkg *p)
{
    rvx_free(p, p->log);
    free(p);
}

static const char *text(unsigned number)
{
    static char path[64], copy[1 << 16];
    snprintf(path, sizeof path, "/Reprise/Logs/test/%u.log", number);
    struct fake *f = find(path, 0);
    if (!f)
        return NULL;
    assert(f->size < sizeof copy);
    memcpy(copy, f->data, f->size);
    copy[f->size] = 0;
    return copy;
}

static const char *body(unsigned number)
{
    const char *t = text(number);
    assert(t);
    const char *line = strchr(t, '\n');
    assert(line);
    return line + 1;
}

static void reset(void)
{
    for (unsigned i = 0; i < 32; i++) {
        free(files[i].data);
        memset(files + i, 0, sizeof files[i]);
    }
    fail_open = 0;
    allocations = 0;
    declared = enabled = 1;
}

static void off_path(void)
{
    reset();
    declared = 0;
    Pkg *p = make();
    assert(p->logging == 0);
    assert(rv_log_write(H(p), RV_LOG_LEVEL_INFO, "x") == 0);
    rv_log_start(H(p));
    assert(rvx_log_drain(p) == NOT_FOUND);
    declared = 1;
    enabled = 0;
    rvx_log_refresh(p);
    assert(p->logging == 1);
    assert(rv_log_info(H(p), "x") == 0);
    assert(rv_log_flush(H(p)) == NOT_FOUND);
    assert(!allocations && !p->log && !text(1) && !folders_made);
    assert(!library_loads);
    destroy(p);
}

static void header_and_cleaning(void)
{
    reset();
    Pkg *p = make();
    assert(p->logging == 2);
    assert(rv_log_info(H(p), "hello %d", 5) == 10);
    /* An invalid byte, a newline and a CESU-8 pair for U+1F600. */
    rv_log_warn(H(p), "%s", "a\xff" "b\ncd\xed\xa0\xbd\xed\xb8\x80");
    char wide[700];
    memset(wide, 'x', sizeof wide - 1);
    wide[sizeof wide - 1] = 0;
    rv_log_error(H(p), "%s", wide);
    assert(rv_log_flush(H(p)) == OK);
    const char *b = body(1);
    assert(!strncmp(text(1), "2026-12-22 14:05:09 test 1.2.3\n", 31));
    assert(!strncmp(b, "I hello 5\nW a\xef\xbf\xbd" "b cd\xf0\x9f\x98\x80\nE ", 27));
    const char *last = strstr(b, "E ");
    assert(strlen(last) == RVX_LOG_LINE && last[RVX_LOG_LINE - 1] == '\n');
    /* The next flush appends to the same file. */
    rv_log_debug(H(p), "more");
    assert(rv_log_flush(H(p)) == OK);
    assert(strstr(body(1), "\nD more\n") && !text(2));
    assert(allocations == 1);
    destroy(p);
}

static void dropped_lines(void)
{
    reset();
    Pkg *p = make();
    char line[101];
    memset(line, 'y', 100);
    line[100] = 0;
    for (int i = 0; i < 100; i++)
        rv_log_info(H(p), "%s", line);
    assert(p->log->used == 39 * 103 && p->log->dropped == 61);
    assert(rv_log_flush(H(p)) == OK);
    const char *b = body(1);
    assert(strlen(b) == 39 * 103 + strlen("[61 lines dropped]\n"));
    assert(!strcmp(b + 39 * 103, "[61 lines dropped]\n"));
    assert(p->log->used == 0 && p->log->dropped == 0);
    destroy(p);
}

static void numbering(void)
{
    reset();
    Pkg *p = make();
    rv_log_info(H(p), "first");
    assert(rv_log_flush(H(p)) == OK && text(1));
    /* Lines before rv_log_start finish the old file. */
    rv_log_info(H(p), "old");
    rv_log_start(H(p));
    rv_log_info(H(p), "new");
    assert(rv_log_flush(H(p)) == OK);
    assert(!strcmp(body(1), "I first\nI old\n"));
    assert(!strcmp(body(2), "I new\n"));
    /* A start with no line after it opens nothing yet. */
    rv_log_start(H(p));
    assert(rv_log_flush(H(p)) == OK && !text(3));
    rv_log_info(H(p), "third");
    assert(rv_log_flush(H(p)) == OK && !strcmp(body(3), "I third\n"));
    for (unsigned n = 4; n <= 7; n++) {
        rv_log_start(H(p));
        rv_log_info(H(p), "run %u", n);
        assert(rv_log_flush(H(p)) == OK);
    }
    assert(!text(1) && !text(2));
    for (unsigned n = 3; n <= 7; n++)
        assert(text(n));
    /* A file at 1 MiB ends; the next line opens the next number. */
    p->log->offset = RVX_LOG_FILE_LIMIT;
    rv_log_info(H(p), "big");
    assert(rv_log_flush(H(p)) == OK && !strcmp(body(8), "I big\n") && !text(3));
    /* After a restart the lines continue the newest file under a new header. */
    destroy(p);
    Pkg *again = make();
    rv_log_info(H(again), "boot");
    assert(rv_log_flush(H(again)) == OK && !text(9));
    assert(!strcmp(body(8), "I big\n2026-12-22 14:05:09 test 1.2.3\nI boot\n"));
    rv_log_start(H(again));
    rv_log_info(H(again), "next");
    assert(rv_log_flush(H(again)) == OK && !strcmp(body(9), "I next\n"));
    /* A newest file at 1 MiB takes no more lines after a restart. */
    find("/Reprise/Logs/test/9.log", 0)->size = RVX_LOG_FILE_LIMIT;
    destroy(again);
    Pkg *third = make();
    rv_log_info(H(third), "full");
    assert(rv_log_flush(H(third)) == OK && !strcmp(body(10), "I full\n"));
    /* A file deleted over USB opens a new one. */
    fake_delete(&(struct osos_path){0, "/Reprise/Logs/test/10.log"});
    rv_log_info(H(third), "after delete");
    assert(rv_log_flush(H(third)) == OK && !strcmp(body(10), "I after delete\n"));
    destroy(third);
}

static void failure(void)
{
    reset();
    Pkg *p = make();
    fail_open = 1;
    rv_log_info(H(p), "lost");
    assert(rv_log_flush(H(p)) == NOT_FOUND);
    assert(rv_log_info(H(p), "ignored") == 0);
    assert(rv_log_flush(H(p)) == NOT_FOUND);
    fail_open = 0;
    assert(rv_log_info(H(p), "still ignored") == 0);
    rv_log_start(H(p));
    rv_log_info(H(p), "back");
    assert(rv_log_flush(H(p)) == OK && !strcmp(body(1), "I back\n"));
    /* Turning Logging off and on also ends the stop. */
    fail_open = 1;
    rv_log_info(H(p), "lost again");
    assert(rv_log_flush(H(p)) == NOT_FOUND && rv_log_info(H(p), "x") == 0);
    fail_open = 0;
    enabled = 0;
    rvx_log_refresh(p);
    enabled = 1;
    rvx_log_refresh(p);
    rv_log_info(H(p), "on again");
    assert(rv_log_flush(H(p)) == OK && strstr(body(1), "I on again\n"));
    destroy(p);
}

static void one_drain(void)
{
    reset();
    Pkg *p = make();
    rv_log_info(H(p), "waiting");
    p->log->draining = 1;
    assert(rv_log_flush(H(p)) == CONFLICT && p->log->used == 10 && !text(1));
    p->log->draining = 0;
    assert(rv_log_flush(H(p)) == OK && !strcmp(body(1), "I waiting\n"));
    destroy(p);
}

static void switched_off(void)
{
    reset();
    Pkg *p = make();
    rv_log_info(H(p), "pending");
    enabled = 0;
    rvx_log_refresh(p);
    assert(rv_log_flush(H(p)) == NOT_FOUND && p->log->used == 0 && !text(1));
    destroy(p);
}

int main(void)
{
    off_path();
    header_and_cleaning();
    dropped_lines();
    numbering();
    failure();
    one_drain();
    switched_off();
    reset();
    puts("rvx_log ok");
    return 0;
}
