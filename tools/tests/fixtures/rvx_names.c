/* SPDX-License-Identifier: GPL-3.0-only */
/* What a name of rv_file_open stands for. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define _Static_assert(...)
#include "../../../core/apple/osos.h"
#include "../../../core/runtime/services/files.h"
#include "../../../rvx-sdk/rv_api.h"
#undef _Static_assert
#include "../../../core/runtime/services/names.c"

static const char written[] =
    "/.scrobbler.log\0/playback-v3*\0/Music/a.*\0/iPod_Control/iTunes";

int rvx_package_lists(const Pkg *p, struct rvx_lists *out)
{
    (void)p;
    *out = (struct rvx_lists){.writes = written, .write_count = 4};
    return RVX_LISTS_OK;
}

const char *rvx_lists_text(const char *first, uint32_t count, uint32_t index)
{
    if (index >= count)
        return NULL;
    while (index--)
        first += strlen(first) + 1;
    return first;
}

#define DATA "/Reprise/Data/Extensions/sample"
static Pkg *p;

/* `path` is NULL when the name is refused with `result`. */
static void check(const char *name, int use, int result, const char *path)
{
    struct osos_path out;
    memset(&out, 0x5a, sizeof out);
    int got = rvx_file_resolve(p, name, use, &out);
    if (got != result || (path && strcmp(out.text, path))) {
        fprintf(stderr, "%s, use %d: %d %s\n", name, use, got, out.text);
        abort();
    }
    assert(got != OK || (path && !out.volume));
}

/* One name with the same answer for a read, a write and a list. */
static void same(const char *name, int result, const char *path)
{
    for (int use = RVX_FILE_READ; use <= RVX_FILE_LIST; use++)
        check(name, use, result, path);
}

int main(void)
{
    static const char strings[] = "Themes\0Fonts";
    struct rvx_manifest manifest = {.content = 0, .content_count = 2};
    p = calloc(1, sizeof *p + 1);
    assert(p);
    p->manifest = &manifest;
    p->strings = strings;
    strcpy(p->id, "sample");
    enum { READ = RVX_FILE_READ, WRITE = RVX_FILE_WRITE, LIST = RVX_FILE_LIST };

    /* The data folder. */
    same("a.bin", OK, DATA "/a.bin");
    same("presets/rock.bin", OK, DATA "/presets/rock.bin");
    same("presets\\rock.bin", OK, DATA "/presets/rock.bin");
    same("Musik \xc3\xbc.txt", OK, DATA "/Musik \xc3\xbc.txt");
    check("", LIST, OK, DATA);
    check("", READ, BAD_ARGUMENT, NULL);
    check("", WRITE, BAD_ARGUMENT, NULL);
    check("presets/", LIST, OK, DATA "/presets");
    check("presets/", READ, BAD_ARGUMENT, NULL);
    same(NULL, BAD_ARGUMENT, NULL);
    same("..", BAD_ARGUMENT, NULL);
    same("../other/a", BAD_ARGUMENT, NULL);
    same("a/../b", BAD_ARGUMENT, NULL);
    same("a/./b", BAD_ARGUMENT, NULL);
    same("a//b", BAD_ARGUMENT, NULL);
    same("a\\\\b", BAD_ARGUMENT, NULL);
    same("a./b", BAD_ARGUMENT, NULL);
    same("a /b", BAD_ARGUMENT, NULL);
    same("a.", BAD_ARGUMENT, NULL);
    same("a\n", BAD_ARGUMENT, NULL);
    same("a\x7f", OK, DATA "/a\x7f");
    check("a*", WRITE, BAD_ARGUMENT, NULL);
    check("a?", WRITE, BAD_ARGUMENT, NULL);
    check("a<b>|\"", WRITE, BAD_ARGUMENT, NULL);

    /* Places of the future are refused. */
    same("data:other/a", BAD_ARGUMENT, NULL);
    same("asset:song", BAD_ARGUMENT, NULL);
    same("a:b", BAD_ARGUMENT, NULL);

    /* Content folders. */
    check("cache:a/b", READ, OK, "/Reprise/Cache/Extensions/sample/a/b");
    check("cache:a/b", WRITE, OK, "/Reprise/Cache/Extensions/sample/a/b");
    check("cache:", LIST, OK, "/Reprise/Cache/Extensions/sample");
    check("cache:", READ, BAD_ARGUMENT, NULL);
    check("cache:", WRITE, BAD_ARGUMENT, NULL);
    same("cache:../x", BAD_ARGUMENT, NULL);
    same("cache:/a", BAD_ARGUMENT, NULL);
    check("content:Themes/a.rvt", READ, OK, "/Reprise/Themes/a.rvt");
    check("CONTENT:themes/a.rvt", READ, OK, "/Reprise/themes/a.rvt");
    check("content:Fonts", LIST, OK, "/Reprise/Fonts");
    check("content:Fonts/", LIST, OK, "/Reprise/Fonts");
    check("content:Themes/a.rvt", WRITE, RV_READ_ONLY, NULL);
    same("content:", BAD_ARGUMENT, NULL);
    same("content:/Themes/a", BAD_ARGUMENT, NULL);
    same("content:Data/Extensions/other/a", BAD_ARGUMENT, NULL);
    same("content:Themesx/a", BAD_ARGUMENT, NULL);
    same("content:Theme/a", BAD_ARGUMENT, NULL);
    same("content:Themes/../Data", BAD_ARGUMENT, NULL);

    /* The firmware. */
    check("firmware:", READ, OK, "/Reprise/Firmware/reprise.bin");
    check("firmware:", WRITE, RV_READ_ONLY, NULL);
    check("firmware:", LIST, BAD_ARGUMENT, NULL);
    same("firmware:a", BAD_ARGUMENT, NULL);

    /* The disk. */
    check("/", LIST, OK, "/");
    check("/", READ, BAD_ARGUMENT, NULL);
    check("/iPod_Control\\iTunes/iTunesDB", READ, OK, "/iPod_Control/iTunes/iTunesDB");
    check("\\iPod_Control\\Music", LIST, OK, "/iPod_Control/Music");
    same("//a", BAD_ARGUMENT, NULL);
    check("/Reprisex/a", READ, OK, "/Reprisex/a");
    check("/Recordings/a~1", READ, OK, "/Recordings/a~1");
    same("/Reprise", BAD_ARGUMENT, NULL);
    same("/reprise/Data/Extensions/other/a", BAD_ARGUMENT, NULL);
    same("/Reprise./a", BAD_ARGUMENT, NULL);
    same("\\REPRISE\\a", BAD_ARGUMENT, NULL);
    same("/REPRIS~1/a", BAD_ARGUMENT, NULL);
    same("/RE12AB~1/a", BAD_ARGUMENT, NULL);
    same("/re*/a", BAD_ARGUMENT, NULL);

    /* `writes`: a file, a folder and the start of a name. */
    check("/.scrobbler.log", WRITE, OK, "/.scrobbler.log");
    check("/.Scrobbler.LOG", WRITE, OK, "/.Scrobbler.LOG");
    check("/.scrobbler.log2", WRITE, RV_READ_ONLY, NULL);
    check("/.scrobbler.lo", WRITE, RV_READ_ONLY, NULL);
    check("/playback-v3", WRITE, OK, "/playback-v3");
    check("/playback-v3-12ab.tsv", WRITE, OK, "/playback-v3-12ab.tsv");
    check("/playback-v2.tsv", WRITE, RV_READ_ONLY, NULL);
    check("/Music/a.txt", WRITE, OK, "/Music/a.txt");
    check("/Music/b.txt", WRITE, RV_READ_ONLY, NULL);
    check("/iPod_Control/iTunes/a", WRITE, OK, "/iPod_Control/iTunes/a");
    check("/iPod_Control/iTunesX/a", WRITE, RV_READ_ONLY, NULL);
    check("/other.txt", WRITE, RV_READ_ONLY, NULL);

    /* 257 bytes fit with the folder. */
    char full[300];
    memset(full, 'a', sizeof full);
    memcpy(full, DATA "/", strlen(DATA "/"));
    const char *name = full + strlen(DATA "/");
    full[257] = 0;
    check(name, READ, OK, full);
    full[257] = 'a';
    full[258] = 0;
    same(name, BAD_ARGUMENT, NULL);
    full[258] = 'a';
    full[299] = 0;
    same(name, BAD_ARGUMENT, NULL);
    free(p);
    return 0;
}
