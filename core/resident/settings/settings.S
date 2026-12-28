/* SPDX-License-Identifier: GPL-3.0-only */

#include "osos.h"

.syntax unified
.cpu arm926ej-s
.arm
.text
.balign 4

/* r0 is the native preferences object + 4. */
.global cfw_preferences_hook
.type cfw_preferences_hook,%function
cfw_preferences_hook:
    push {r4, lr}
    mov r4, r0
    ldr r12, =ADDR_Preferences_LoadFile
    blx r12
    sub r0, r4, #4
    bl cfw_settings_boot
    pop {r4, pc}

.ltorg
