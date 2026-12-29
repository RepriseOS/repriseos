/* SPDX-License-Identifier: GPL-3.0-only */
/* A font gets the characters of the texts drawn with it once until Apple frees strikes
 * (glyphs.c). */
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#pragma GCC diagnostic ignored "-Wpragmas"
#pragma GCC diagnostic ignored "-Wunknown-warning-option"
#pragma GCC diagnostic ignored "-Wint-to-pointer-cast"
#pragma GCC diagnostic ignored "-Wint-to-void-pointer-cast"
#pragma GCC diagnostic ignored "-Wpointer-to-int-cast"
#pragma GCC diagnostic ignored "-Wvoid-pointer-to-int-cast"
#define _Static_assert(...)
#include "../../../core/apple/osos.h"
#include "../../../core/resident/patch.h"
#undef PATCH_ARM
#define PATCH_ARM
#include "../../../core/runtime/internal.h"
#include "../../../core/runtime/ui/screen.h"
#undef _Static_assert
#undef NATIVE_CALL
#define NATIVE_CALL(name) host_##name

struct chars {
    char have[128];
};
static struct chars known[3], fonts[3];
static int alive, builds, plain_font = -1;

static void *host_BitSet_Init(void *set, uint32_t capacity, uint32_t tag);
static void host_BitSet_Clear(void *set);
static void *host_UI_GetSelectionModel(void);
static int host_SelectionModel_GlyphsReady(void *model);
static void *host_BitSet_AddUtf8(void *set, const char *text);

#include "../../../core/runtime/ui/glyphs.c"

static int font_of(const void *set)
{
    for (int i = 0; i < 3; i++)
        if (set == asked[i])
            return i;
    return -1;
}

static void *host_BitSet_Init(void *set, uint32_t capacity, uint32_t tag)
{
    int i = font_of(set);
    assert(i >= 0 && capacity == Font_GlyphSetCapacity && tag == HeapTag_CharacterSet);
    memset(&known[i], 0, sizeof known[i]);
    RV_FIELD(set, BitSet_count, u32) = 0;
    alive++;
    return set;
}

static void host_BitSet_Clear(void *set)
{
    int i = font_of(set);
    assert(i >= 0);
    memset(&known[i], 0, sizeof known[i]);
    RV_FIELD(set, BitSet_count, u32) = 0;
}

static int glyphs_ready = 1;

static void *host_UI_GetSelectionModel(void)
{
    return &glyphs_ready;
}

static int host_SelectionModel_GlyphsReady(void *model)
{
    return *(int *)model;
}

static void *host_BitSet_AddUtf8(void *set, const char *text)
{
    int i = font_of(set);
    struct chars *c = i >= 0 ? &known[i] : set;
    for (; *text; text++) {
        char *have = &c->have[(uint8_t)*text & 127];
        if (i >= 0 && !*have)
            RV_FIELD(set, BitSet_count, u32)++;
        *have = 1;
    }
    return set;
}

u32 rvx_strikes_freed;

void *rvx_font_glyphs(unsigned index)
{
    return (int)index == plain_font ? NULL : &fonts[index];
}

void rvx_build_text_glyphs(void)
{
    builds++;
    memset(fonts, 0, sizeof fonts); /* the build deletes the sets */
}

static int wanted(unsigned font, char c)
{
    return fonts[font].have[(uint8_t)c];
}

int main(void)
{
    rvx_want_glyphs(RV_FONT_TEXT, NULL);
    rvx_want_glyphs(RV_FONT_TEXT, "");
    assert(!alive && !rvx_build_wanted_glyphs() && !builds);

    rvx_want_glyphs(RV_FONT_TEXT, "ab");
    assert(wanted(RV_FONT_TEXT, 'a') && !wanted(RV_FONT_TITLE, 'a') && alive == 1);
    assert(rvx_build_wanted_glyphs() && !rvx_build_wanted_glyphs() && builds == 1);

    /* Known characters ask for nothing, for another font they do. */
    rvx_want_glyphs(RV_FONT_TEXT, "ba");
    assert(!rvx_build_wanted_glyphs());
    rvx_want_glyphs(RV_FONT_TITLE, "ba");
    assert(wanted(RV_FONT_TITLE, 'a') && !wanted(RV_FONT_TEXT, 'a') && alive == 2);
    assert(rvx_build_wanted_glyphs());

    /* rv_gfx_text takes an unknown font for the text font. */
    rvx_want_glyphs(200, "ab@");
    assert(wanted(RV_FONT_TEXT, '@') && rvx_build_wanted_glyphs() && builds == 3);

    /* A font that draws every character. */
    plain_font = RV_FONT_LARGE;
    rvx_want_glyphs(RV_FONT_LARGE, "ab");
    assert(!rvx_build_wanted_glyphs());

    /* Apple can free what was built. */
    rvx_strikes_freed++;
    rvx_want_glyphs(RV_FONT_TEXT, "ab");
    assert(wanted(RV_FONT_TEXT, 'a') && alive == 3 && rvx_build_wanted_glyphs());

    /* The characters wait for the end of Apple's preload. */
    glyphs_ready = 0;
    rvx_want_glyphs(RV_FONT_TEXT, "c");
    assert(!rvx_build_wanted_glyphs() && !rvx_build_wanted_glyphs());
    glyphs_ready = 1;
    assert(wanted(RV_FONT_TEXT, 'c') && rvx_build_wanted_glyphs());
    return 0;
}
