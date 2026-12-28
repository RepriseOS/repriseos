/* SPDX-License-Identifier: GPL-3.0-only */

#include "osos.h"
#include "resident/patch.h"
#include "runtime/runtime.h"

/* Registration and live menus borrow the same mutable row payloads. */
PATCH_ARM void reprise_ui_append_resource_block(void *list, void *data, uint32_t size,
                                                uint32_t metadata)
{
    osos_resource_block_append(list, data, size, metadata);
    const uint32_t *selectors = list;
    if (selectors[ResourceBlockList_type / 4] != Resource_ITEM || size < 0x34)
        return;
    uint32_t item = ((const uint32_t *)data)[MenuRow_id / 4];
    rvx_append_menu_row(list, selectors[ResourceBlockList_id / 4], item, data, size,
                        metadata);
}
