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

/* Apple's player opens its reader without checking that one exists
 * (0x081db824: ldr r0, [r4, #0x7c]; ldr r1, [r0]). The factory runs on another
 * thread, so the reader can still be on its way: wait for it, and fail the open
 * (status 3 in r6) only if it never arrives, instead of faulting. */
.global cfw_player_open_guard
.type cfw_player_open_guard,%function
cfw_player_open_guard:
    ldr r0, [r4, #0x7c]
    cmp r0, #0
    ldrne r1, [r0]
    ldrne pc, =OSOS_PLAYER_OPEN_RESUME
    mov r0, r5
    bl cfw_player_wait_reader
    cmp r0, #0
    ldrne r1, [r0]
    ldrne pc, =OSOS_PLAYER_OPEN_RESUME
    mov r6, #3
    ldr pc, =OSOS_PLAYER_OPEN_FAILED
.ltorg
