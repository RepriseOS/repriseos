/* SPDX-License-Identifier: GPL-3.0-only */

/* See now_playing_art.S. */

#include "patch.h"

void cfw_np_art_format(void);

PATCH_CALL_WORD(0x081001f0, 0xe1d40bb8u, cfw_np_art_format); /* ldrh r0, [r4, #0xb8] */

/* Apple's art-present preview. The main-menu handler for "Now Playing"
 * (0x08226474) always emits NoArtNowPlayingHilited; the main menu's events
 * also map NowPlayingContentHilited to MainMenus_Main_Screen_NowPlaying
 * (SLyt 0x0dad07c4, SSin 0xae), which 2.0.5 never uses. Emit that instead.
 * It has no text. Its picture is the animated image view the Music preview
 * uses (View 0x0dad01c1, 'imgc', animation SANI 0), bound to the Now Playing
 * model's property 0x7f18; unlike the player's 0x7f05 cover it keeps its
 * image with an 8 MiB block cache. */
__attribute__((aligned(4))) const char cfw_np_content_event[] = "NowPlayingContentHilited";
PATCH_POINTER(0x082264b0, 0x08907918, cfw_np_content_event);

