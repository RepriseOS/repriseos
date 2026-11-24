/* SPDX-License-Identifier: GPL-3.0-only */

#include "osos.h"

.syntax unified
.cpu arm926ej-s
.arm
.text
.balign 4

/* Replaces `bl LocationStore` in the location MHOD importer, where r0 = record,
 * r1 = UTF-8 text, r2 = UTF-16 unit count and r8 = the import reader. */
.global cfw_location_store_hook
.type cfw_location_store_hook,%function
cfw_location_store_hook:
    mov r3, r8
    b cfw_location_store

/* The two native instructions displaced by the entry jump. `movs` sets the
 * flags the native `cmpne` that follows relies on. */
.global cfw_location_path_original
.type cfw_location_path_original,%function
cfw_location_path_original:
    push {r3, r4, r5, lr}
    movs r4, r1
    ldr pc, =OSOS_LOCATION_PATH_RESUME
.ltorg
