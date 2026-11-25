/* SPDX-License-Identifier: GPL-3.0-only */

/*
 * int codec_call_on_stack(int (*fn)(void *), void *arg, void *stack_top)
 *
 * Runs fn(arg) on a private stack. The decoders keep large arrays on the
 * stack, and the firmware's audio threads were sized for its own decoders.
 */

    .arm
    .syntax unified
    .text
    .global codec_call_on_stack
    .type codec_call_on_stack, %function
codec_call_on_stack:
    push    {r4, lr}
    mov     r4, sp
    bic     sp, r2, #7          @ AAPCS: 8-byte aligned at public interfaces
    mov     r3, r0
    mov     r0, r1
    blx     r3
    mov     sp, r4
    pop     {r4, pc}
    .size codec_call_on_stack, . - codec_call_on_stack
