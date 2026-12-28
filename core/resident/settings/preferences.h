/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include <stdint.h>

/* Names are volume-0 paths such as "iPod_Control\\Device\\CFWPreferences".
 * Record validation belongs to the caller. Short transfers are failures. */
enum reprise_preferences_read_result {
    REPRISE_PREFERENCES_IO_ERROR = -2,
    REPRISE_PREFERENCES_SHORT = -1,
    REPRISE_PREFERENCES_MISSING,
    REPRISE_PREFERENCES_OK,
};

int reprise_preferences_read_status(const char *name, void *record, uint32_t size);
int reprise_preferences_write(const char *name, const void *record, uint32_t size);
void reprise_preferences_delete(const char *name);
