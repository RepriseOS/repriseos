/* SPDX-License-Identifier: GPL-3.0-only */

#include "osos.h"

.syntax unified
.cpu arm926ej-s
.arm
.text
.balign 4

/* r0 is the native preferences object + 4. */
.global reprise_preferences_hook
.type reprise_preferences_hook,%function
reprise_preferences_hook:
    push {r4, lr}
    mov r4, r0
    ldr r12, =ADDR_Preferences_LoadFile
    blx r12
    sub r0, r4, #4
    bl reprise_settings_boot
    pop {r4, pc}

.ltorg
