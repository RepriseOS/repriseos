/* SPDX-License-Identifier: GPL-3.0-only */

/* See now_playing_art.S. */

#include "patch.h"

void cfw_np_art_format(void);

PATCH_CALL_WORD(0x081001f0, 0xe1d40bb8u, cfw_np_art_format); /* ldrh r0, [r4, #0xb8] */
