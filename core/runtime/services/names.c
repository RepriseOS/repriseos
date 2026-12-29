/* SPDX-License-Identifier: GPL-3.0-only */
/* The names of files: what the start of one means, and where it may lead. */
#include "files.h"
#include "runtime/loader/manifest_lists.h"
#include "runtime/loader/package.h"
#include "osos.h"
#include "rv_api.h"

static u32 lower(char c)
{
    return (u32)(uint8_t)c - 'A' < 26 ? (u32)c + 32 : (uint8_t)c;
}

u32 rvx_name_starts(const char *text, const char *head)
{
    u32 n = 0;
    for (; head[n]; n++)
        if (lower(text[n]) != lower(head[n]))
            return 0;
    return n;
}

/* Whether `text` is `folder` or lies inside it. */
static int inside(const char *text, const char *folder)
{
    u32 n = rvx_name_starts(text, folder);
    return n && (!text[n] || text[n] == '/');
}

static int put(struct osos_path *path, u32 *used, const char *s)
{
    for (; *s; s++) {
        if (*used >= sizeof path->text - 1)
            return 0;
        path->text[(*used)++] = *s;
    }
    path->text[*used] = 0;
    return 1;
}

/* Appends `name`, its parts split by "/" or "\". Refuses an empty part, one
 * that ends in a dot or a space ("." and ".." among them), a control character
 * and ":", and for a write what FAT cannot store. A folder to list may end in
 * a separator. */
static int put_name(struct osos_path *path, u32 *used, const char *name, int use)
{
    for (char last = '/';; name++) {
        char c = *name == '\\' ? '/' : *name;
        if (!c || c == '/') {
            if (!c && last == '/' && use == RVX_FILE_LIST)
                path->text[--*used] = 0;
            else if (last == '/' || last == '.' || last == ' ')
                return 0;
            if (!c)
                return 1;
        } else if ((uint8_t)c < 32 || c == ':') {
            return 0;
        } else if (use == RVX_FILE_WRITE &&
                   (c == '*' || c == '?' || c == '"' || c == '<' || c == '>' ||
                    c == '|')) {
            return 0;
        }
        if (!put(path, used, (const char[]){c, 0}))
            return 0;
        last = c;
    }
}

/* Whether the first part of `text` can reach /Reprise: the name, or a short
 * name FAT made of it, such as REPRIS~1. */
static int ours(const char *text)
{
    if (inside(text, "/reprise"))
        return 1;
    if (!rvx_name_starts(text, "/re"))
        return 0;
    for (text++; *text && *text != '/'; text++)
        if (*text == '~' || *text == '*' || *text == '?')
            return 1;
    return 0;
}

/* An entry of `writes`: a file or a folder, or the start of a name with "*". */
static int may_write(Pkg *p, const char *text)
{
    struct rvx_lists lists;
    if (rvx_package_lists(p, &lists) != RVX_LISTS_OK)
        return 0;
    for (u32 i = 0; i < lists.write_count; i++) {
        const char *s = rvx_lists_text(lists.writes, lists.write_count, i);
        u32 n = 0;
        while (s[n] && s[n] != '*' && lower(s[n]) == lower(text[n]))
            n++;
        if (s[n] == '*' || (!s[n] && (!text[n] || text[n] == '/')))
            return 1;
    }
    return 0;
}

static int content(const Pkg *p, const char *name)
{
    const char *s = p->strings + p->manifest->content;
    for (u32 i = 0; i < p->manifest->content_count; i++) {
        if (inside(name, s))
            return 1;
        while (*s++) {
        }
    }
    return 0;
}

int rvx_file_resolve(Pkg *p, const char *name, int use, struct osos_path *path)
{
    u32 used = 0, n;
    path->volume = 0;
    path->text[0] = 0;
    if (!name)
        return BAD_ARGUMENT;
    if (*name == '/' || *name == '\\') {
        put(path, &used, "/");
        if (!name[1])
            return use == RVX_FILE_LIST ? OK : BAD_ARGUMENT;
        if (!put_name(path, &used, name + 1, use) || ours(path->text))
            return BAD_ARGUMENT;
        return use == RVX_FILE_WRITE && !may_write(p, path->text) ? RV_READ_ONLY : OK;
    }
    if ((n = rvx_name_starts(name, "content:"))) {
        put(path, &used, "/Reprise/");
        if (!put_name(path, &used, name + n, use) || !content(p, path->text + 9))
            return BAD_ARGUMENT;
        return use == RVX_FILE_WRITE ? RV_READ_ONLY : OK;
    }
    if ((n = rvx_name_starts(name, "firmware:"))) {
        put(path, &used, "/Reprise/Firmware/reprise.bin");
        return name[n] || use == RVX_FILE_LIST ? BAD_ARGUMENT
               : use == RVX_FILE_WRITE         ? RV_READ_ONLY
                                               : OK;
    }
    n = rvx_name_starts(name, "cache:");
    name += n;
    if (!put(path, &used, n ? "/Reprise/Cache/Extensions/" : "/Reprise/Data/Extensions/") ||
        !put(path, &used, p->id))
        return BAD_ARGUMENT;
    if (!*name)
        return use == RVX_FILE_LIST ? OK : BAD_ARGUMENT;
    return put(path, &used, "/") && put_name(path, &used, name, use) ? OK
                                                                     : BAD_ARGUMENT;
}
