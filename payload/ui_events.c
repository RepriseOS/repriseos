/* SPDX-License-Identifier: GPL-3.0-only */
#include "rvx/runtime.h"
#include "osos.h"
#include "patch.h"

/* After Apple loaded a layout's events, the runtime adds the extensions'. */
PATCH_ARM void cfw_ui_load_events(void *layout)
{
    osos_ui_load_layout_events(layout);
    unsigned char *object = layout;
    uint32_t *screen = *(uint32_t **)(object + 0x58);
    cfw_rvx_menu_events(object + 0x38, screen ? screen[1] : 0,
                        *(uint32_t *)(object + 8));
}

/* The controller makes its own copy before clearing the layout's source map.
 * Keep the source with the cached Now Playing layout across wheel updates.
 * Layout destruction still releases it. Leave other screens on Apple's path. */
PATCH_ARM void cfw_now_playing_release_events(void *layout)
{
    unsigned char *object = layout;
    uint32_t *screen = *(uint32_t **)(object + 0x58);
    if (screen && screen[1] == 0x0dad096c)
        return;
    ((void (*)(void *))OSOS_UI_CLEAR_LAYOUT_EVENTS)(layout);
}
