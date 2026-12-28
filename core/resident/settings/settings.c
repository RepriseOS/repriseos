/* SPDX-License-Identifier: GPL-3.0-only */
#include "ui_visibility.h"
#include "osos.h"
#include "resident/patch.h"
#include "resident/panic/recovery.h"
#include "runtime/runtime.h"
#include "store.h"

static void *native_preferences;

/* Runs after the native Preferences load; the disk is spinning at boot, so a
 * migrated store is written now instead of waiting for sleep. */
void cfw_settings_boot(void *preferences)
{
    native_preferences = preferences;
    cfw_store_load();
    cfw_recovery_prepare();
    cfw_rvx_boot(preferences);
    cfw_store_flush();
}

/* Each store tracks its own dirty state, including RVX-only edits. */
PATCH_ARM void cfw_settings_flush(void *preferences)
{
    cfw_rvx_flush();
    if (preferences)
        osos_preferences_flush(preferences);
    cfw_store_flush();
}

/* The UI task can sleep through every LCD-off timer poll. */
volatile uint32_t cfw_sleep_count;

void cfw_settings_save(void)
{
    cfw_settings_flush(native_preferences);
}

/* The save comes before the native sleep powers the disk down. */
PATCH_ARM uint32_t cfw_sleep(int mode)
{
    cfw_sleep_count++;
    cfw_settings_save();
    cfw_rvx_sleep();
    uint32_t result = ((uint32_t (*)(int))ADDR_Power_EnterLightSleep)(mode);
    cfw_rvx_wake();
    return result;
}

PATCH_ARM void cfw_settings_reset(void *model)
{
    osos_reset_all_settings(model);
    cfw_store_clear();
    cfw_rvx_reset();
}

PATCH_ARM int cfw_settings_action(void *controller, const char *action,
                                  uint32_t argument)
{
    return osos_settings_action(controller, action, argument);
}

PATCH_ARM int cfw_settings_property(void *model, uint32_t type, uint32_t property,
                                    uintptr_t *out)
{
    if (cfw_rvx_property(type, property, out))
        return 1;

    int result = osos_settings_property(model, type, property, out);
    if (result)
        cfw_ui_visibility_adjust_property(type, property, out);

    return result;
}

PATCH_ARM int cfw_settings_indexed_property(void *model, uint32_t type,
                                            uint32_t property, uint32_t index,
                                            uintptr_t *out)
{
    if (cfw_rvx_indexed_property(type, property, index, out))
        return 1;

    return cfw_ui_visibility_property(model, type, property, index, out);
}
