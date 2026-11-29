/* SPDX-License-Identifier: GPL-3.0-only */

/*
 * Genius Mixes only while nothing is playing.
 *
 * Opening Genius Mixes during playback froze the UI (playback carried on);
 * opening it with playback stopped or paused works. Until the cause is found,
 * selecting the row while a track plays does nothing. The main menus
 * controller's HandleGotoGeniusMixes (0x0822598c) is the only code that emits
 * GotoGeniusMixes, GotoGeniusMixesIntro and GotoSingleGeniusMix, so this
 * covers the Main and Music menu rows. Pause first to open it.
 */

#include <stdint.h>

#include "patch.h"

#define GOTO_GENIUS_MIXES 0x0822598c         /* push {r4-r7, lr}; sub sp, sp, #28 */
#define GAME_AUDIO_PLAYBACK_STATE 0x082bd5a4 /* 0 stopped, 1 playing, 2 paused */

int cfw_goto_genius_mixes_original(void *controller, uint32_t a, uint32_t b, uint32_t c);

PATCH_ARM int cfw_goto_genius_mixes(void *controller, uint32_t a, uint32_t b, uint32_t c)
{
    if (((uint8_t (*)(void))GAME_AUDIO_PLAYBACK_STATE)() == 1)
        return 1; /* handled: stay on the menu */
    return cfw_goto_genius_mixes_original(controller, a, b, c);
}

PATCH_JUMP(GOTO_GENIUS_MIXES, 0xe92d40f0, 0xe24dd01c, cfw_goto_genius_mixes);
