/* SPDX-License-Identifier: GPL-3.0-only */

/* The characters of the texts canvases draw.
 *
 * A font draws only characters that were built for it. Apple builds those of a contact
 * or an event for the fonts of its own screens, and a canvas can draw the text in
 * another one. A text with a character that its font was not asked for since Apple last
 * freed strikes asks for it. A draw may not build. rvx_canvas_drawn does, and
 * rvx_layers_complete_text at the start of a move. The screen then draws again with the
 * new characters.
 *
 * Apple's preload collects the characters of all screens in many steps and then builds
 * font by font. A build in between would take what it has collected so far. */

#include "runtime/ui/screen.h"
#include "osos.h"
#include "rv_api.h"

/* The characters each font was asked for. */
static u32 asked[RV_FONT_COUNT][(BitSet_bytes + 3) / 4];
static u32 asked_at[RV_FONT_COUNT];
static uint8_t has_asked, waiting;

static void *asked_of(unsigned font)
{
    if (has_asked & 1u << font) {
        if (asked_at[font] != rvx_strikes_freed)
            NATIVE_CALL(BitSet_Clear)(asked[font]);
    } else {
        NATIVE_CALL(BitSet_Init)(asked[font], Font_GlyphSetCapacity, HeapTag_CharacterSet);
        has_asked |= (uint8_t)(1u << font);
    }
    asked_at[font] = rvx_strikes_freed;
    return asked[font];
}

void rvx_want_glyphs(unsigned font, const char *text)
{
    if (!text || !*text)
        return;
    if (font >= RV_FONT_COUNT)
        font = RV_FONT_TEXT;
    void *set = asked_of(font);
    u32 before = RV_FIELD(set, BitSet_count, u32);
    NATIVE_CALL(BitSet_AddUtf8)(set, text);
    if (RV_FIELD(set, BitSet_count, u32) == before)
        return;
    void *wanted = rvx_font_glyphs(font);
    if (!wanted)
        return;
    NATIVE_CALL(BitSet_AddUtf8)(wanted, text);
    waiting = 1;
}

static int preloading(void)
{
    void *model = NATIVE_CALL(UI_GetSelectionModel)();
    return !model || !NATIVE_CALL(SelectionModel_GlyphsReady)(model);
}

int rvx_build_wanted_glyphs(void)
{
    if (!waiting || preloading())
        return 0;
    waiting = 0;
    rvx_build_text_glyphs();
    return 1;
}
