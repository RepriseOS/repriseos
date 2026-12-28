/* SPDX-License-Identifier: GPL-3.0-only */
#include "runtime/runtime.h"
#include "osos.h"
#include "resident/patch.h"

/* After Apple loaded a layout's events, the runtime adds the extensions'. */
PATCH_ARM void cfw_ui_load_events(void *layout)
{
    osos_ui_load_layout_events(layout);
    unsigned char *object = layout;
    uint32_t *screen = *(uint32_t **)(object + Layout_screen);
    uint32_t screen_id = screen ? screen[LayoutScreen_id / sizeof *screen] : 0;
    cfw_rvx_menu_events(object + Layout_events, screen_id,
                        *(uint32_t *)(object + Layout_id));
}
