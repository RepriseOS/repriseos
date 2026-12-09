/* SPDX-License-Identifier: GPL-3.0-only */

/* Text pools; see text.h. A pool is one heap block counted to its holder:
 * this header, then struct rvx_texts as stored. The front pool of a holder
 * answers lookups; the others stay chained behind it, since rows and panes
 * may point into them. A switch to a language whose pool is in the chain
 * moves that pool to the front. */

#include "text.h"
#include "native_ui.h"
#include "osos.h"
#include "../../rvx-sdk/osos-2.0.5.h"

#define PREFIX "translations/"
#define MAX_POOL (64u << 10)
#define KIND_TRANSLATIONS 3

struct rvx_pool {
    struct rvx_pool *older;
    u32 bytes;  /* of the rvx_texts that follows */
    u32 offset; /* of its entry in the file */
};

static struct rvx_pool *core_pool;
static char locale[6] = "en_US";
/* The pool entries to read, best first: the locale's, its language's, English. */
static u32 names[3];

static const struct rvx_texts *texts_of(const struct rvx_pool *p)
{
    return (const struct rvx_texts *)(p + 1);
}

/* FNV-1a of "translations/" and the first `letters` of `tag`. */
static u32 entry_name(const char *tag, u32 letters)
{
    u32 hash = 2166136261u;
    for (const char *c = PREFIX; *c; c++)
        hash = (hash ^ (uint8_t)*c) * 16777619u;
    for (u32 i = 0; i < letters && tag[i]; i++)
        hash = (hash ^ (uint8_t)tag[i]) * 16777619u;
    return hash;
}

/* The locale of the language preference `language`, from Apple's table of
 * GameLanguage records; English for a preference it lacks. */
static void set_locale(u32 language)
{
    const uint8_t *record = (const uint8_t *)ADDR_GameSettings_LanguageTable;
    const char *found = "en_US";
    for (; RV_FIELD(record, GameLanguage_preference, u32); record += GameLanguage_bytes)
        if (RV_FIELD(record, GameLanguage_preference, u32) == language)
            found = RV_FIELD(record, GameLanguage_locale, const char *);
    u32 n = 0, under = 0;
    for (; n < sizeof locale - 1 && found[n]; n++) {
        locale[n] = found[n];
        if (found[n] == '_' && !under)
            under = n;
    }
    locale[n] = 0;
    names[0] = entry_name(locale, n);
    names[1] = entry_name(locale, under ? under : n);
    names[2] = entry_name("en", 2);
}

const char *rvx_text_locale(void)
{
    return locale;
}

const char *rvx_text(const Pkg *p, uint16_t id)
{
    const struct rvx_pool *pool = !p || (id & RV_TEXT_STOCK_BIT) ? core_pool : p->pool;
    id &= ~RV_TEXT_STOCK_BIT;
    if (!pool || id >= texts_of(pool)->count)
        return "";
    return (const char *)texts_of(pool) + texts_of(pool)->offsets[id];
}

/* The first of the three names among the raw pool entries of `count`
 * catalog entries; 0 without one. */
static int best(const struct entry *catalog, u32 count, struct entry *out)
{
    u32 found = 0;
    for (u32 e = 0; e < count; e++)
        for (u32 i = 0; i < (found ? found - 1 : 3); i++)
            if (catalog[e].name == names[i] && catalog[e].kind == KIND_TRANSLATIONS &&
                !catalog[e].codec) {
                found = i + 1;
                *out = catalog[e];
            }
    return found != 0;
}

static int valid(const struct rvx_texts *t, u32 bytes)
{
    if (bytes < sizeof *t || t->count > 0x7fff || sizeof *t + 2 * t->count > bytes ||
        ((const char *)t)[bytes - 1])
        return 0;
    for (u32 i = 0; i < t->count; i++)
        if (t->offsets[i] >= bytes)
            return 0;
    return 1;
}

/* Pool entry `e`, counted to `p`: from the package's file, or for NULL from
 * the open reprise.bin. NULL without a readable one or memory, *memory set
 * when the allocation failed. */
static struct rvx_pool *read_pool(Pkg *p, void *file, const struct entry *e, int *memory)
{
    *memory = 0;
    if (e->size > MAX_POOL)
        return NULL;
    struct rvx_pool *pool = osos_import_alloc(sizeof *pool + e->size);
    if (!pool) {
        *memory = 1;
        return NULL;
    }
    pool->bytes = e->size;
    pool->offset = e->offset;
    void *texts = pool + 1;
    int ok;
    if (p) {
        File *f;
        ok = rvx_open_entry(p, e, &f) == OK;
        if (ok) {
            ok = rvx_read_exact(p, f, texts, e->size);
            rvx_file_close(p, f);
        }
    } else {
        u32 got;
        ok = !osos_file_seek(file, e->offset, 0) &&
             !osos_file_read(file, texts, e->size, &got) && got == e->size;
    }
    if (!ok || !valid(texts, e->size)) {
        osos_import_free(pool);
        return NULL;
    }
    rvx_count_alloc(p, sizeof *pool + e->size);
    return pool;
}

int rvx_text_load(Pkg *p)
{
    struct entry e;
    int memory = 0;
    struct rvx_pool *pool = best(p->catalog + p->manifest->modules,
                                 p->entries - p->manifest->modules, &e)
                                ? read_pool(p, NULL, &e, &memory)
                                : NULL;
    if (!pool) {
        if (memory)
            p->failure = RVX_FAIL_NO_MEMORY;
        return 0;
    }
    pool->older = p->pool;
    p->pool = pool;
    return 1;
}

/* Puts the pool of the new language for `p`, the runtime for NULL, in front
 * of the ones it holds: the held one when the chain has it, else read. Without
 * one the texts stay as they are. */
static void refresh(Pkg *p, void *file, const struct entry *e, struct rvx_pool **head)
{
    struct rvx_pool *pool = NULL;
    int memory;
    /* A region of the same language reads the same entry: the front stays. */
    if (*head && (*head)->offset == e->offset && (*head)->bytes == e->size)
        return;
    for (struct rvx_pool **link = head; *link; link = &(*link)->older)
        if ((*link)->offset == e->offset && (*link)->bytes == e->size) {
            pool = *link;
            *link = pool->older;
            break;
        }
    if (!pool)
        pool = read_pool(p, file, e, &memory);
    if (!pool)
        return;
    pool->older = *head;
    *head = pool;
}

static void refresh_core(void)
{
    struct entry catalog[RVX_CORE_ASSETS_MAX], e;
    u32 count;
    void *file = rvx_core_assets(catalog, &count);
    if (!file)
        return;
    if (best(catalog, count, &e))
        refresh(NULL, file, &e, &core_pool);
    osos_file_close(file);
}

/* A new language is stored, by Settings > Language or by the preferences
 * sync that applies the saved one after boot, and Apple's views rebuild
 * next: the pools and the runtime's copies of row labels follow first. A
 * package's file is the one it started from: the runtime holds its catalog. */
static u32 language_set(const void *next)
{
    u32 before = names[0];
    set_locale(NATIVE_CALL(Preferences_GetLanguage)());
    /* At boot Apple applies the language the runtime read from the preferences. */
    if (names[0] == before)
        return rvx_next(next, 0, 0, 0, 0, 0, 0);
    refresh_core();
    struct entry e;
    for (Pkg *p = rvx_packages; p; p = p->next)
        if (p->pool && best(p->catalog + p->manifest->modules,
                            p->entries - p->manifest->modules, &e))
            refresh(p, NULL, &e, &p->pool);
    rvx_menus_relabel();
    rvx_screens_relabel();
    return rvx_next(next, 0, 0, 0, 0, 0, 0);
}

static const struct rvx_hook language_hooks[] = {
    {0xddafbc2f /* SettingsModel_SetLanguage_Stored_call */, (u32)language_set, 0, 0, 0},
    {0x9bf3420f /* SettingsModel_ApplyLanguage_Stored_call */, (u32)language_set, 0, 0, 0},
};

void rvx_text_boot(const void *preferences)
{
    int32_t index = RV_FIELD(preferences, PreferencesFile_language_index, int32_t);
    set_locale(Preference_LanguageFirst + (u32)index);
    refresh_core();
    for (u32 i = 0; i < sizeof language_hooks / sizeof *language_hooks; i++)
        rvx_bind_core(language_hooks + i);
}
