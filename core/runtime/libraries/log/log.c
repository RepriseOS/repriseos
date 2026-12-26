/* SPDX-License-Identifier: GPL-3.0-only */
#include "runtime/ui/screen.h"
#include "resident/cfw.h"
#include "osos.h"
#include "runtime/services/directory.h"
#include "rv_api.h"

/* The runtime's formatter. rv_libc.h declares it for a short call, which
 * a library cannot make. */
uint32_t rv_vformat(char *out, uint32_t capacity, const char *format, va_list args);

/* An extension's log: lines go into a buffer on any task and reach
 * /Reprise/Logs/<id>/<n>.log from rv_log_flush and the settings flush, one
 * drain at a time. A new file starts at rv_log_start and at 1 MiB; after a
 * restart the lines continue the newest file. The newest RVX_LOG_FILES stay.
 *
 * A core library (loader/library.c) behind the rv_log_* functions of
 * services/log.c. It loads when an extension's Logging switch is on, at boot or
 * at the switch, and stays for the boot. */
enum {
    RVX_LOG_BYTES = 4096,
    RVX_LOG_LINE = 512,
    RVX_LOG_FILE_LIMIT = 1u << 20,
    RVX_LOG_FILES = 5,
};

struct rvx_log {
    u32 used, dropped;
    u32 number; /* the file being written, 0 for none */
    u32 offset; /* its length */
    u32 split;  /* where the lines after rv_log_start begin */
    u32 starts; /* rv_log_start calls; a drain compares it */
    uint8_t start, failed, draining;
    char data[RVX_LOG_BYTES];
};

/* One character of `s` (`n` bytes left) as a code point; U+FFFD for an
 * invalid unit, which consumes the bytes up to the bad one. A CESU-8
 * surrogate pair reads as the one character it encodes. */
static u32 decode(const uint8_t *s, u32 n, u32 *cp)
{
    u32 b = s[0], need, lo = 0x80, hi = 0xbf;
    if (b < 0x80) {
        *cp = b;
        return 1;
    }
    *cp = 0xfffd;
    if (b < 0xc2 || b > 0xf4)
        return 1;
    need = b < 0xe0 ? 1 : b < 0xf0 ? 2 : 3;
    if (b == 0xe0)
        lo = 0xa0;
    else if (b == 0xf0)
        lo = 0x90;
    else if (b == 0xf4)
        hi = 0x8f;
    u32 c = b & (0x3f >> need);
    for (u32 j = 1; j <= need; j++) {
        if (j >= n || s[j] < (j == 1 ? lo : 0x80) || s[j] > (j == 1 ? hi : 0xbf))
            return j;
        c = c << 6 | (s[j] & 0x3f);
    }
    if (c < 0xd800 || c > 0xdfff) {
        *cp = c;
        return need + 1;
    }
    if (c < 0xdc00 && n >= 6 && s[3] == 0xed && s[4] >= 0xb0 && s[4] <= 0xbf &&
        s[5] >= 0x80 && s[5] <= 0xbf) {
        u32 low = 0xdc00 | (s[4] & 0x0f) << 6 | (s[5] & 0x3f);
        *cp = 0x10000 + ((c - 0xd800) << 10) + (low - 0xdc00);
        return 6;
    }
    return 3;
}

static u32 encode(u32 cp, uint8_t *out)
{
    if (cp < 0x80) {
        out[0] = (uint8_t)cp;
        return 1;
    }
    if (cp < 0x800) {
        out[0] = (uint8_t)(0xc0 | cp >> 6);
        out[1] = (uint8_t)(0x80 | (cp & 0x3f));
        return 2;
    }
    if (cp < 0x10000) {
        out[0] = (uint8_t)(0xe0 | cp >> 12);
        out[1] = (uint8_t)(0x80 | (cp >> 6 & 0x3f));
        out[2] = (uint8_t)(0x80 | (cp & 0x3f));
        return 3;
    }
    out[0] = (uint8_t)(0xf0 | cp >> 18);
    out[1] = (uint8_t)(0x80 | (cp >> 12 & 0x3f));
    out[2] = (uint8_t)(0x80 | (cp >> 6 & 0x3f));
    out[3] = (uint8_t)(0x80 | (cp & 0x3f));
    return 4;
}

/* `in` as shortest-form UTF-8 in at most `cap` bytes, control characters as
 * spaces: a line stays one line. Returns the bytes written; *all is 1 when
 * the whole input fitted. */
static u32 clean(char *out, u32 cap, const char *in, u32 len, int *all)
{
    const uint8_t *s = (const uint8_t *)in;
    u32 i = 0, o = 0;
    while (i < len) {
        u32 cp, k = decode(s + i, len - i, &cp);
        if (cp < 0x20 || cp == 0x7f)
            cp = ' ';
        uint8_t bytes[4];
        u32 e = encode(cp, bytes);
        if (o + e > cap)
            break;
        for (u32 j = 0; j < e; j++)
            out[o++] = (char)bytes[j];
        i += k;
    }
    *all = i >= len;
    return o;
}

/* The buffer, allocated on first use; another task may race to it. */
static struct rvx_log *buffer(Pkg *p)
{
    if (p->log)
        return p->log;
    struct rvx_log *log = rvx_alloc(p, sizeof *log);
    if (!log)
        return NULL;
    u32 irq = cfw_rvx_lock();
    if (!p->log) {
        p->log = log;
        log = NULL;
    }
    cfw_rvx_unlock(irq);
    if (log)
        rvx_free(p, log);
    return p->log;
}

/* The letter a line starts with, by its level. */
static const char level_letters[] = {[RV_LOG_LEVEL_DEBUG] = 'D',
                                     [RV_LOG_LEVEL_INFO] = 'I',
                                     [RV_LOG_LEVEL_WARN] = 'W',
                                     [RV_LOG_LEVEL_ERROR] = 'E'};

/* rv_log_write for `p`, whose switch is on. */
static u32 log_write(Pkg *p, u32 level, const char *format, va_list args)
{
    if (level < RV_LOG_LEVEL_DEBUG || level > RV_LOG_LEVEL_ERROR)
        return 0;
    struct rvx_log *log = buffer(p);
    if (!log || log->failed)
        return 0;
    char line[RVX_LOG_LINE];
    u32 n = rv_vformat(line, sizeof line, format, args);
    u32 irq = cfw_rvx_lock();
    u32 room = RVX_LOG_BYTES - log->used;
    u32 cap = room < RVX_LOG_LINE ? room : RVX_LOG_LINE;
    char *out = log->data + log->used;
    int all = 0;
    u32 k = 0;
    if (cap >= 4) {
        out[0] = level_letters[level];
        out[1] = ' ';
        k = 2 + clean(out + 2, cap - 3, line, n, &all);
    }
    /* A line cut at the line cap stays; a line the full buffer cuts is dropped. */
    if (cap >= 4 && (all || cap == RVX_LOG_LINE)) {
        out[k++] = '\n';
        log->used += k;
    } else {
        log->dropped++;
    }
    u32 used = log->used;
    cfw_rvx_unlock(irq);
    return used;
}

/* rv_log_start for `p`, whose switch is on. */
static void log_start(Pkg *p)
{
    struct rvx_log *log = buffer(p);
    if (!log)
        return;
    u32 irq = cfw_rvx_lock();
    log->start = 1;
    log->failed = 0;
    log->split = log->used;
    log->starts++;
    cfw_rvx_unlock(irq);
}

static u32 put(char *out, u32 at, const char *s)
{
    while (*s)
        out[at++] = *s++;
    out[at] = 0;
    return at;
}

static u32 put_number(char *out, u32 at, u32 n, u32 width)
{
    char digits[10];
    u32 count = 0;
    do {
        digits[count++] = (char)('0' + n % 10);
        n /= 10;
    } while (n);
    while (count < width)
        digits[count++] = '0';
    while (count)
        out[at++] = digits[--count];
    out[at] = 0;
    return at;
}

/* "/Reprise/Logs/<id>", and with a number "/Reprise/Logs/<id>/<n>.log". */
static void log_path(const Pkg *p, u32 number, struct osos_path *path)
{
    path->volume = 0;
    u32 at = put(path->text, 0, "/Reprise/Logs/");
    at = put(path->text, at, p->id);
    if (number) {
        at = put(path->text, at, "/");
        at = put_number(path->text, at, number, 0);
        put(path->text, at, ".log");
    }
}

/* The number of a log file name, 0 for any other name. */
static u32 log_number(const char *name)
{
    u32 n = 0, digits = 0;
    while (*name >= '0' && *name <= '9' && digits < 9) {
        n = n * 10 + (u32)(*name++ - '0');
        digits++;
    }
    return digits && cfw_string_equal(name, ".log") ? n : 0;
}

struct scan {
    u32 newest, below, olds, old[8];
};

/* The newest log number in `folder`, and up to 8 numbers below `below`. */
static void scan_logs(struct scan *scan, const struct osos_path *folder)
{
    struct osos_directory_iterator dir;
    struct osos_native_path_string entry;
    uint8_t is_dir;
    osos_path_string_init(&entry);
    osos_directory_init(&dir, folder->text, 0);
    while (osos_directory_next(&dir, &entry, &is_dir)) {
        u32 n = is_dir ? 0 : log_number(osos_path_string_text(&entry));
        if (n > scan->newest)
            scan->newest = n;
        if (n && n < scan->below && scan->olds < 8)
            scan->old[scan->olds++] = n;
    }
    osos_directory_destroy(&dir);
    osos_path_string_destroy(&entry);
}

static int write_file(Pkg *p, u32 number, u32 offset, const char *data, u32 bytes)
{
    struct osos_path path;
    log_path(p, number, &path);
    void *handle;
    if (osos_file_open(&path, 2, &handle))
        return NOT_FOUND;
    u32 written = 0;
    int ok = !osos_file_seek(handle, offset, 0) &&
             !osos_file_write(handle, data, bytes, &written) && written == bytes;
    osos_file_close(handle);
    return ok ? OK : NOT_FOUND;
}

/* "<date> <time> <id> <version>\n" into `out` of 96 bytes; its length. */
static u32 header(const Pkg *p, char *out)
{
    u32 fields[6] = {0}; /* second, minute, hour, day, month, year */
    NATIVE_CALL(GameSystem_GetDateTime)(fields);
    u32 at = put_number(out, 0, fields[5] % 10000, 4);
    at = put(out, at, "-");
    at = put_number(out, at, fields[4] % 100, 2);
    at = put(out, at, "-");
    at = put_number(out, at, fields[3] % 100, 2);
    at = put(out, at, " ");
    at = put_number(out, at, fields[2] % 100, 2);
    at = put(out, at, ":");
    at = put_number(out, at, fields[1] % 100, 2);
    at = put(out, at, ":");
    at = put_number(out, at, fields[0] % 100, 2);
    at = put(out, at, " ");
    at = put(out, at, p->id);
    const struct rvx_manifest *m = p->manifest;
    if (m && m->text[3] < m->strings) {
        out[at++] = ' ';
        const char *version = p->strings + m->text[3];
        for (u32 i = 0; version[i] && at < 94; i++)
            out[at++] = version[i];
    }
    out[at++] = '\n';
    return at;
}

/* The length of log file `number`; RVX_LOG_FILE_LIMIT when it cannot be read. */
static u32 file_size(const Pkg *p, u32 number)
{
    struct osos_path path;
    log_path(p, number, &path);
    void *handle;
    u32 size = RVX_LOG_FILE_LIMIT;
    if (osos_file_open(&path, 1, &handle))
        return size;
    if (osos_file_size(handle, &size))
        size = RVX_LOG_FILE_LIMIT;
    osos_file_close(handle);
    return size;
}

/* Opens the file the lines go to, with a header: the newest file after a
 * restart while it is under RVX_LOG_FILE_LIMIT, else the next number. A new
 * file deletes the files older than the newest RVX_LOG_FILES. */
static int open_file(Pkg *p, struct rvx_log *log, int fresh)
{
    struct osos_path folder;
    log_path(p, 0, &folder);
    typedef int (*mkdir_fn)(const char *, u32);
    ((mkdir_fn)ADDR_Directory_CreateWithParents)(folder.text, 0);
    struct scan scan = {0};
    scan_logs(&scan, &folder);
    char text[96];
    u32 bytes = header(p, text);
    if (!fresh && !log->number && scan.newest) {
        u32 size = file_size(p, scan.newest);
        if (size < RVX_LOG_FILE_LIMIT) {
            if (write_file(p, scan.newest, size, text, bytes) != OK)
                return NOT_FOUND;
            log->number = scan.newest;
            log->offset = size + bytes;
            return OK;
        }
    }
    u32 number = scan.newest + 1;
    struct osos_path path;
    log_path(p, number, &path);
    osos_file_delete(&path); /* a write keeps the bytes past its end */
    if (write_file(p, number, 0, text, bytes) != OK)
        return NOT_FOUND;
    log->number = number;
    log->offset = bytes;
    if (number <= RVX_LOG_FILES)
        return OK;
    for (int pass = 0; pass < 4; pass++) {
        struct scan old = {.below = number - (RVX_LOG_FILES - 1)};
        scan_logs(&old, &folder);
        for (u32 i = 0; i < old.olds; i++) {
            log_path(p, old.old[i], &path);
            osos_file_delete(&path);
        }
        if (old.olds < 8)
            break;
    }
    return OK;
}

/* A file deleted or changed over USB since the last write opens a new one. */
static int append(Pkg *p, struct rvx_log *log, const char *data, u32 bytes, int fresh)
{
    if (!bytes)
        return OK;
    if (!fresh && log->number && log->offset < RVX_LOG_FILE_LIMIT &&
        file_size(p, log->number) != log->offset)
        fresh = 1;
    if ((fresh || !log->number || log->offset >= RVX_LOG_FILE_LIMIT) &&
        open_file(p, log, fresh || log->number) != OK)
        return NOT_FOUND;
    if (write_file(p, log->number, log->offset, data, bytes) != OK)
        return NOT_FOUND;
    log->offset += bytes;
    return OK;
}

static int log_drain(Pkg *p)
{
    struct rvx_log *log = p->log;
    if (p->logging != 2) {
        if (log) {
            u32 irq = cfw_rvx_lock();
            if (!log->draining) {
                log->used = log->dropped = log->split = 0;
                log->start = 0;
            }
            cfw_rvx_unlock(irq);
        }
        return NOT_FOUND;
    }
    if (!log)
        return OK;
    /* One drain at a time: a second one returns at once. */
    u32 irq = cfw_rvx_lock();
    int busy = log->draining;
    u32 used = log->used, dropped = log->dropped, split = log->split;
    u32 starts = log->starts;
    int start = log->start, failed = log->failed;
    if (!busy && !failed) {
        log->draining = 1;
        log->dropped = 0;
    }
    cfw_rvx_unlock(irq);
    if (busy)
        return CONFLICT;
    if (failed)
        return NOT_FOUND;
    if (!start)
        split = used;
    char marker[40];
    u32 marker_bytes = 0;
    if (dropped) {
        marker_bytes = put(marker, 0, "[");
        marker_bytes = put_number(marker, marker_bytes, dropped, 0);
        marker_bytes = put(marker, marker_bytes, " lines dropped]\n");
    }
    /* The lines before rv_log_start end the old file. A start with nothing
     * after it waits for its first line. */
    int fresh = start && (used > split || marker_bytes);
    int result = append(p, log, log->data, split, 0);
    if (result == OK)
        result = append(p, log, log->data + split, used - split, fresh);
    if (result == OK)
        result = append(p, log, marker, marker_bytes, fresh && used == split);
    irq = cfw_rvx_lock();
    if (result != OK) {
        log->failed = 1;
        log->used = log->dropped = log->split = 0;
        log->start = 0;
    } else {
        for (u32 i = used; i < log->used; i++)
            log->data[i - used] = log->data[i];
        log->used = log->used > used ? log->used - used : 0;
        if (p->logging != 2) {
            log->used = log->split = 0;
            log->start = 0;
        } else if (log->starts != starts)
            log->split -= used;
        else if (fresh)
            log->start = 0;
        else
            log->split = 0;
    }
    log->draining = 0;
    cfw_rvx_unlock(irq);
    return result;
}

/* The switch of `p` turned on: this also ends a stop after a failed write. */
static void log_resume(Pkg *p)
{
    if (!p->log)
        return;
    u32 irq = cfw_rvx_lock();
    p->log->failed = 0;
    cfw_rvx_unlock(irq);
}

const struct rvx_log_calls rvx_log_calls = {log_write, log_start, log_drain, log_resume};
