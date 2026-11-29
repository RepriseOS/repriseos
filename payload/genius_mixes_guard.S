/* SPDX-License-Identifier: GPL-3.0-only */

/* Apple's HandleGotoGeniusMixes past the two words genius_mixes_guard.c
 * replaces with its jump. */

.syntax unified
.cpu arm926ej-s
.arm
.text
.balign 4

.global cfw_goto_genius_mixes_original
.type cfw_goto_genius_mixes_original,%function
cfw_goto_genius_mixes_original:
    push {r4, r5, r6, r7, lr}
    sub sp, sp, #28
    ldr pc, =0x08225994
.size cfw_goto_genius_mixes_original, .-cfw_goto_genius_mixes_original
.ltorg
