/* SPDX-License-Identifier: GPL-3.0-only */

/* See now_playing_art.S. */

#include <stdint.h>
#include "patch.h"

void cfw_np_art_format(void);

PATCH_CALL_WORD(0x081001f0, 0xe1d40bb8u, cfw_np_art_format); /* ldrh r0, [r4, #0xb8] */

/* Apple's art-present preview. The main-menu handler for "Now Playing"
 * (0x08226474) always emits NoArtNowPlayingHilited; the main menu's events
 * also map NowPlayingContentHilited to MainMenus_Main_Screen_NowPlaying
 * (full-pane artwork, no title: its caption box has no layout in 2.0.5),
 * which 2.0.5 never uses. Emit that instead. Its art comes from the menu's
 * own artwork code rather than the player's, which loses its cover when the
 * block cache is small. */
__attribute__((aligned(4))) const char cfw_np_content_event[] = "NowPlayingContentHilited";
PATCH_POINTER(0x082264b0, 0x08907918, cfw_np_content_event);

/* A BitmapView keeps its drawing context (view+0x15c, ready flag at +0xa1)
 * across hide and show, and the visibility callback (0x08100318) does not
 * refresh it. For a dynamic 'Draw' source such as the Now Playing artwork,
 * the provider may have retired those pixels meanwhile (artwork sessions
 * evict when the block cache shrinks), so the preview showed stale or no art
 * until the property changed. Drop the context on every visibility change,
 * as 0x081000bc does, and let the view reload at its next show or paint.
 * Static 'BMap' views keep their cache. Found and fixed the same way by
 * iOpenPod (GPL-3.0): docs/research/classic-menu-artwork-lifetime-2026-11-18.md. */
#define BITMAP_VIEW_VISIBILITY 0x08100318
#define GRAPHICS_CONTEXT_DESTROY 0x0825b038
#define OPERATOR_DELETE 0x082a1730

__attribute__((target("arm"), aligned(4))) void
cfw_np_art_visibility(uint8_t *view, uint32_t a, uint32_t b, uint32_t c)
{
    if (*(uint32_t *)(view + 0x40) == 0x44726177) { /* 'Draw' */
        void *context = *(void **)(view + 0x15c);
        view[0xa1] = 0;
        if (context) {
            context = ((void *(*)(void *))GRAPHICS_CONTEXT_DESTROY)(context);
            ((void (*)(void *))OPERATOR_DELETE)(context);
            *(void **)(view + 0x15c) = 0;
        }
    }
    ((void (*)(uint8_t *, uint32_t, uint32_t, uint32_t))BITMAP_VIEW_VISIBILITY)(view, a, b, c);
}
PATCH_POINTER(0x089889a8, BITMAP_VIEW_VISIBILITY, cfw_np_art_visibility); /* BitmapView vtable */
