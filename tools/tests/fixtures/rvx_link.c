/* SPDX-License-Identifier: GPL-3.0-only */
/* Each check of a module's file and descriptor names itself. */
#pragma GCC diagnostic ignored "-Wpragmas"
#pragma GCC diagnostic ignored "-Wunknown-warning-option"
#pragma GCC diagnostic ignored "-Wpointer-to-int-cast"
#pragma GCC diagnostic ignored "-Wvoid-pointer-to-int-cast"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#define _Static_assert(...)
#include "../../../core/apple/osos.h"
#include "../../../core/runtime/loader/package.h"
#include "../../../rvx-sdk/rv_api.h"
#undef _Static_assert
/* The build hands these over; the tests import from a third library. */
#define CORE_LIBRARY_HASH 1u
#define REPRISE_LIBRARY_HASH 2u
#define osos_import_alloc(bytes) calloc(1, bytes)
#include "../../../core/runtime/loader/link.c"

static const uint8_t *file_data;
static u32 file_left;
static int entries_ok = 1, rows_ok = 1;

int rvx_read_exact(Pkg *p, File *f, void *out, u32 bytes)
{
    (void)p, (void)f;
    if (bytes > file_left)
        return 0;
    memcpy(out, file_data, bytes);
    file_data += bytes;
    file_left -= bytes;
    return 1;
}

int rvx_entries_valid(const Pkg *p, const struct menu_entry *e, u32 count)
{
    (void)p, (void)e, (void)count;
    return entries_ok;
}

int rvx_stock_rows_valid(Pkg *p, const struct screen *s, u32 count, int main_module)
{
    (void)p, (void)s, (void)count, (void)main_module;
    return rows_ok;
}

u32 rvx_hash(const char *s)
{
    return (u32)strlen(s);
}

Pkg *rvx_library(u32 hash)
{
    (void)hash;
    return NULL;
}

int rvx_is_library(const struct rvx_manifest *m)
{
    (void)m;
    return 0;
}

u32 rvx_library_export(u32 index, u32 symbol)
{
    (void)index, (void)symbol;
    return 0;
}

int rvx_trim_bitmaps(u32 bytes)
{
    (void)bytes;
    return 0;
}

void rvx_count_alloc(Pkg *p, u32 bytes)
{
    (void)p, (void)bytes;
}

void rvx_file_close(Pkg *p, File *f)
{
    (void)p, (void)f;
}

void rvx_sync(const void *from, const void *to)
{
    (void)from, (void)to;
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

int rvx_bind_reason(Pkg *p, const struct rvx_hook *h)
{
    (void)p, (void)h;
    return OK;
}

void rvx_moves_need(Pkg *p, const struct screen *screens, u32 count)
{
    (void)p, (void)screens, (void)count;
}

int reprise_restart(void)
{
    return 0;
}

int reprise_extension_startup_set(uint32_t index, int state)
{
    (void)index, (void)state;
    return 0;
}

static struct {
    struct rvx_descriptor d;
    struct screen screens[2];
    struct row row;
    struct background background;
} image;
static Pkg p;
static struct rvx_module module = {.image = (uint8_t *)&image, .size = sizeof image};

static void fresh(void)
{
    memset(&image, 0, sizeof image);
    image.d.size = sizeof image.d;
    image.d.screens = image.screens;
    image.d.screen_count = 2;
    image.screens[0].kind = image.screens[1].kind = RV_SCREEN_KIND_CANVAS;
    p.refused = NULL;
    p.refused_at = 0;
}

static void refused(u32 index, const char *reason, unsigned at)
{
    assert(!descriptor_valid(&p, index, &module, &image.d));
    assert(p.refused && !strcmp(p.refused, reason) && p.refused_at == at);
    fresh();
}

static void test_descriptor(void)
{
    static uint32_t outside[64];
    fresh();
    assert(descriptor_valid(&p, 0, &module, &image.d) && !p.refused);
    image.d.size -= 4;
    refused(0, "the descriptor has the size of another API", 0);
    image.d.hooks = (void *)outside, image.d.count = 1;
    refused(0, "the hooks lie outside the module", 0);
    image.d.settings = (void *)outside, image.d.setting_count = 1;
    refused(0, "the settings lie outside the module", 0);
    image.d.screens = (void *)outside;
    refused(0, "the screens lie outside the module", 0);
    image.d.entries = (void *)outside, image.d.entry_count = 1;
    refused(0, "the menu entries lie outside the module", 0);
    image.d.indicators = (void *)outside, image.d.indicator_count = 1;
    refused(0, "the indicators lie outside the module", 0);
    image.d.indicator_count = 1;
    refused(1, "only the main module may have indicators, controls and ready", 0);
    image.d.controls = (void *)outside, image.d.control_count = 1;
    refused(0, "the controls lie outside the module", 0);
    image.d.control_count = 1;
    refused(1, "only the main module may have indicators, controls and ready", 0);
    image.screens[1].kind = RV_SCREEN_KIND_STATUS + 1;
    refused(0, "unknown kind of screen", 2);
    image.screens[1].kind = RV_SCREEN_KIND_LIST;
    image.screens[1].list.rows = (void *)outside, image.screens[1].list.count = 1;
    refused(0, "rows outside the module in screen", 2);
    image.screens[1].canvas.background = &image.background;
    refused(0, "bad canvas.background in screen", 2);
    image.screens[1].kind = RV_SCREEN_KIND_CHOICE;
    image.screens[1].choice.count = 2;
    refused(0, "no labels in screen", 2);
    image.screens[0].kind = RV_SCREEN_KIND_TEXT;
    image.screens[0].text.count = 1;
    refused(0, "no lines in screen", 1);
    entries_ok = 0;
    refused(0, "a menu entry has a bad place", 0);
    entries_ok = 1;
    rows_ok = 0;
    refused(0, "a stock row is unknown, listed twice or taken", 0);
    rows_ok = 1;
    assert(!descriptor_valid(&p, 0, &module, (void *)outside));
    assert(!strcmp(p.refused, "the descriptor lies outside the module"));
}

/* A module of 8 bytes of code, then what the test appends. */
static void file(struct module_header h, const void *data, u32 bytes, u32 present,
                 const char *reason)
{
    static struct entry catalog;
    static struct rvx_module modules[1];
    static struct rvx_manifest manifest;
    catalog.size = sizeof h + bytes;
    p.catalog = &catalog;
    p.modules = modules;
    p.manifest = &manifest;
    p.strings = "";
    p.refused = NULL;
    file_data = data;
    file_left = present;
    File *f = NULL;
    assert(!rvx_link_module(&p, 0, &h, &f));
    assert(p.refused && !strcmp(p.refused, reason));
    free(modules[0].image);
    modules[0].image = NULL;
}

static void test_file(void)
{
    u32 data[8] = {0};
    file((struct module_header){.text = 6}, data, 8, 8, "its header is damaged");
    file((struct module_header){.text = 8}, data, 8, 4, "the file could not be read");
    data[2] = 2;
    file((struct module_header){.text = 8, .relocs = 1}, data, 12, 12,
         "its relocations are damaged");
    data[2] = 8;
    file((struct module_header){.text = 8, .imports = 1}, data, 20, 20,
         "an import lies outside the module");
    data[2] = 0, data[3] = 3;
    file((struct module_header){.text = 8, .imports = 1}, data, 20, 20,
         "it imports from a library the manifest does not list");
    data[2] = 0, data[3] = 8;
    file((struct module_header){.text = 8, .exports = 1}, data, 16, 16,
         "an export lies outside the module");
}

int main(void)
{
    test_descriptor();
    test_file();
    return 0;
}
