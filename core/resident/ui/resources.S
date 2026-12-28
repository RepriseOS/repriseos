/* SPDX-License-Identifier: GPL-3.0-only */

#include "osos.h"

.syntax unified
.cpu arm926ej-s
.arm
.section .text.entry,"ax",%progbits

.global reprise_resource_hook
.type reprise_resource_hook,%function
reprise_resource_hook:
    push {r4, lr}
    mov r4, r0
    /* Create Apple's override map before the runtime learns the bank. */
    ldr r12, =ADDR_ResourceBank_InitOverrides
    blx r12
    mov r0, r4
    bl rvx_register_ui
    pop {r4, pc}
.ltorg
