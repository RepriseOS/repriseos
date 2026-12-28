/* SPDX-License-Identifier: GPL-3.0-only */

/* Text pools; see text.h. A pool is one heap block counted to its holder:
 * this header, then struct rvx_texts as stored, or its first three ids for a
 * package turned off at startup. The front pool of a holder
 * answers lookups; the others stay chained behind it, since rows and panes
 * may point into them. A switch to a language whose pool is in the chain
 * moves that pool to the front.
 *
 * The scalable fonts draw only the characters built into their glyph strikes,
 * the blocks of characters a font renders ahead of drawing.
 * Apple's preload builds the characters of its own strings. Every character
 * of the pools in front goes into the wanted set of each scalable font up to
 * MAX_TEXT_SIZE, with the digits and the signs of numbers, which texts made
 * at run time show. Each font builds the ones no strike holds yet as an append
 * strike. An append strike leaves the transient strike of Now Playing in
 * place. Disk mode closes the fonts and frees every strike but the permanent
 * ones. A preload pass frees them too once a font holds ten strikes. The
 * runtime builds after each of Apple's preload passes and after a language
 * switch. */

#include "text.h"
#include "runtime/ui/native/native_ui.h"
#include "osos.h"
#include "rv_sites.h"
#include "osos-2.0.5.h"

#define PREFIX "translations/"
#define MAX_POOL (64u << 10)
#define KIND_TRANSLATIONS 3
/* The largest font size the menus, titles, dialogs and text pages use. The
 * clock and the large Now Playing faces above it draw no pool text. */
#define MAX_TEXT_SIZE 80

struct rvx_pool {
    struct rvx_pool *older;
    u32 bytes;  /* of its entry in the file */
    u32 offset; /* of that entry */
};

static struct rvx_pool *core_pool;
static char locale[8] = "en_US";
/* rv_language_set: the package whose language replaces Apple's. */
static const Pkg *language_owner;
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

/* The locale `found` and the pool entries it reads. */
static void set_tag(const char *found)
{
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

/* The locale of the language preference `language`, from Apple's table of
 * GameLanguage records; English for a preference it lacks. */
static void set_locale(u32 language)
{
    const uint8_t *record = (const uint8_t *)ADDR_GameSettings_LanguageTable;
    const char *found = "en_US";
    for (; RV_FIELD(record, GameLanguage_preference, u32); record += GameLanguage_bytes)
        if (RV_FIELD(record, GameLanguage_preference, u32) == language)
            found = RV_FIELD(record, GameLanguage_locale, const char *);
    set_tag(found);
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

/* Offsets inside the texts, a NUL last, and no NUL among the bytes the
 * firmware's decoder takes after a lead byte (1 after 0xc0..0xdf, 2 after
 * 0xe0 and up), so the glyph build never reads past the pool. */
static int valid(const struct rvx_texts *t, u32 bytes)
{
    const uint8_t *b = (const uint8_t *)t;
    if (bytes < sizeof *t || t->count > 0x7fff)
        return 0;
    u32 text = sizeof *t + 2 * t->count;
    if (text > bytes || b[bytes - 1])
        return 0;
    for (u32 i = 0; i < t->count; i++)
        if (t->offsets[i] < text || t->offsets[i] >= bytes)
            return 0;
    for (u32 i = text; i < bytes; i++)
        for (u32 k = b[i] >= 0xe0 ? 2 : b[i] >= 0xc0; k; k--)
            if (i + k >= bytes || !b[i + k])
                return 0;
    return 1;
}

/* Ids 0 to 2 of `full`, the name and the description, as a pool of their own;
 * `full` is freed. A package turned off at startup shows only these. NULL
 * without memory, *memory set then; *held the bytes of the new pool. */
static struct rvx_pool *manifest_only(struct rvx_pool *full, u32 *held, int *memory)
{
    const struct rvx_texts *t = texts_of(full);
    u32 count = t->count < 3 ? t->count : 3, bytes = sizeof *t + 2 * count;
    for (u32 id = 0; id < count; id++)
        for (const char *c = (const char *)t + t->offsets[id];; c++) {
            bytes++;
            if (!*c)
                break;
        }
    struct rvx_pool *pool = osos_import_alloc(sizeof *pool + bytes);
    if (pool) {
        pool->bytes = full->bytes;
        pool->offset = full->offset;
        struct rvx_texts *out = (struct rvx_texts *)(pool + 1);
        out->count = count;
        char *to = (char *)out + sizeof *out + 2 * count;
        for (u32 id = 0; id < count; id++) {
            out->offsets[id] = (uint16_t)(to - (char *)out);
            const char *c = (const char *)t + t->offsets[id];
            while ((*to++ = *c++)) {
            }
        }
        *held = sizeof *pool + bytes;
    } else {
        *memory = 1;
    }
    osos_import_free(full);
    return pool;
}

/* Pool entry `e`, counted to `p`: from the package's file, or for NULL from
 * the open reprise.bin; only ids 0 to 2 for a package turned off at startup.
 * NULL without a readable one or memory, *memory set when the allocation
 * failed. */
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
    u32 held = sizeof *pool + e->size;
    if (p && p->boot_disabled && !(pool = manifest_only(pool, &held, memory)))
        return NULL;
    rvx_count_alloc(p, held);
    return pool;
}

RVX_BOOT int rvx_text_load(Pkg *p)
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
    struct core_assets a;
    struct entry e;
    rvx_core_assets_open(&a);
    if (best(a.catalog, a.count, &e))
        refresh(NULL, a.file, &e, &core_pool);
    rvx_core_assets_close(&a);
}

/* The vtable method at `offset` of a C++ object. */
static uintptr_t method(void *object, u32 offset)
{
    return RV_FIELD(RV_FIELD(object, 0, void *), offset, uintptr_t);
}

static void add_pool(void *set, const struct rvx_pool *pool)
{
    if (!pool)
        return;
    const struct rvx_texts *t = texts_of(pool);
    for (u32 id = 1; id < t->count; id++)
        NATIVE_CALL(BitSet_AddUtf8)(set, (const char *)t + t->offsets[id]);
}

/* UI task. Every scaled font entry's font, from the list at FontCache_Instance + 8. */
void rvx_text_build(void)
{
    void *list = (void *)((uint32_t *)ADDR_FontCache_Instance)[2];
    if (!list)
        return;
    u32 count = RV_FIELD(list, Array_count, u32);
    for (u32 i = 0; i < count; i++) {
        void *entry = NULL;
        if (!((int (*)(void *, int, void *))method(list, Array_get_method))(list, (int)i,
                                                                          &entry) ||
            !entry || RV_FIELD(entry, ScaledFontEntry_size, int16_t) > MAX_TEXT_SIZE)
            continue;
        void *font = RV_FIELD(entry, ScaledFontEntry_font, void *);
        if (!font || !((int (*)(void *))method(font, Font_uses_glyph_set_method))(font) ||
            !((int (*)(void *))method(font, Font_open_method))(font))
            continue;
        void *set = ((void *(*)(void *))method(font, Font_glyph_set_method))(font);
        if (!set)
            continue;
        add_pool(set, core_pool);
        NATIVE_CALL(BitSet_AddUtf8)(set, "0123456789%+-./:");
        for (Pkg *p = rvx_packages; p; p = p->next)
            add_pool(set, p->pool);
        u32 built = 0;
        ((int (*)(void *, u32, u32 *))method(font, Font_build_glyphs_method))(
            font, GlyphStrikeKind_Append, &built);
    }
    NATIVE_CALL(FontCache_BuildAllGlyphs)(GlyphStrikeKind_Append);
}

/* Whether Apple's first preload pass has built the fonts. */
static int fonts_built;

/* UI_PreloadScreenGlyphs_BuildNormal_call: 1 once the pass built every font. */
static u32 preload_built(u32 preloader, u32 kind, u32 incremental, const void *next)
{
    u32 done = rvx_next(next, preloader, kind, incremental, 0, 0, 0);
    if (done) {
        fonts_built = 1;
        rvx_text_build();
        /* An open canvas asks again for the characters it needs. */
        osos_ui_invalidate();
    }
    return done;
}

/* The pools of the new locale in front, the runtime's copies of row labels
 * relabelled and, after the first pass, the characters built. A package's
 * file is the one it started from: the runtime holds its catalog. */
static void switch_pools(void)
{
    refresh_core();
    struct entry e;
    for (Pkg *p = rvx_packages; p; p = p->next) {
        if (p->pool && best(p->catalog + p->manifest->modules,
                            p->entries - p->manifest->modules, &e))
            refresh(p, NULL, &e, &p->pool);
        rvx_resources_relabel(p);
    }
    rvx_menus_relabel();
    rvx_screens_relabel();
    /* An active preload will append the new pools when its last tick finishes. */
    if (fonts_built) {
        void *model = NATIVE_CALL(UI_GetSelectionModel)();
        if (model && NATIVE_CALL(SelectionModel_GlyphsReady)(model))
            rvx_text_build();
    }
}

/* A new language is stored, by Settings > Language or by the preferences
 * sync that applies the saved one after boot, and Apple's views rebuild
 * next: the pools and the runtime's copies of row labels follow first. A
 * package's language keeps its locale while Apple stores the base. */
static u32 language_set(const void *next)
{
    u32 before = names[0];
    if (!language_owner)
        set_locale(NATIVE_CALL(Preferences_GetLanguage)());
    /* At boot Apple applies the language the runtime read from the preferences. */
    if (names[0] != before)
        switch_pools();
    return rvx_next(next, 0, 0, 0, 0, 0, 0);
}

int rvx_text_language(const Pkg *owner, const char *tag)
{
    u32 n = 0;
    while (tag && n < sizeof locale && tag[n])
        n++;
    if (tag && (n < 2 || n >= sizeof locale))
        return BAD_ARGUMENT;
    if (language_owner && language_owner != owner)
        return CONFLICT;
    language_owner = tag ? owner : NULL;
    if (tag)
        set_tag(tag);
    else
        set_locale(NATIVE_CALL(Preferences_GetLanguage)());
    switch_pools();
    return OK;
}

RVX_BOOT void rvx_text_release(const Pkg *p)
{
    if (p == language_owner)
        language_owner = NULL;
}

RVX_BOOT_DATA static const struct rvx_hook text_hooks[] = {
    {RV_SITE_SettingsModel_SetLanguage_Stored_call, (u32)language_set, 0, RV_HOOK_MODE_FILTER,
     0},
    {RV_SITE_SettingsModel_ApplyLanguage_Stored_call, (u32)language_set, 0, RV_HOOK_MODE_FILTER,
     0},
    {RV_SITE_UI_PreloadScreenGlyphs_BuildNormal_call, (u32)preload_built, 0, RV_HOOK_MODE_FILTER,
     0},
};

RVX_BOOT void rvx_text_boot(const void *preferences)
{
    int32_t index = RV_FIELD(preferences, PreferencesFile_language_index, int32_t);
    set_locale(Preference_LanguageFirst + (u32)index);
    refresh_core();
    for (u32 i = 0; i < sizeof text_hooks / sizeof *text_hooks; i++)
        rvx_bind_core(text_hooks + i);
}
