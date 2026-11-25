/* SPDX-License-Identifier: GPL-3.0-only */

#include "osos.h"

.syntax unified
.cpu arm926ej-s
.arm
.text
.balign 4

/* The two native instructions displaced by the reader factory entry jump. */
.global cfw_reader_factory_original
.type cfw_reader_factory_original,%function
cfw_reader_factory_original:
    push {r3, r4, r5, lr}
    mov r0, r1
    ldr pc, =OSOS_READER_FACTORY_RESUME
.ltorg
