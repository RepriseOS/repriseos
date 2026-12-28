/* SPDX-License-Identifier: GPL-3.0-only */

#include "osos-2.0.5.h"
#include "panic.h"

.syntax unified
.cpu arm926ej-s
.arm
.text

.global reprise_abort_entry
.type reprise_abort_entry,%function
reprise_abort_entry:
    /* Capture the abort caller before the C library changes its registers. */
    push {r0-r12, lr}
    mov r0, sp
    mov r1, #0x108
    b reprise_panic_entry
.size reprise_abort_entry, .-reprise_abort_entry

.global reprise_panic_entry
.type reprise_panic_entry,%function
reprise_panic_entry:
    /* Apple's vector wrapper supplies r0=register frame and r1=exception ID. */
    /* A data abort goes to the library pager first while its window is mapped
     * (runtime/libraries/pager). It answers 1 when the access can run again.
     * The wrapper then restores the frame and returns. It restores the frame
     * when the carry flag is set. The compare with 1 sets it. */
    cmp r1, #PANIC_DATA_ABORT
    bne panic_enter
    ldr r2, =reprise_pager_abort
    ldr r2, [r2]
    cmp r2, #0
    beq panic_enter
    push {r0, r1, r4, lr}
    blx r2
    cmp r0, #1
    pop {r0, r1, r4, lr}
    bxeq lr
panic_enter:
    mrs r2, cpsr
    orr r3, r2, #0xc0
    msr cpsr_c, r3
    ldr r4, =reprise_panic_entered
    ldr r3, [r4]
    cmp r3, #0
    bne panic_halt
    mov r3, #1
    str r3, [r4]

    ldr r4, =reprise_panic_frame
    mov r5, r1
    and r1, r1, #0xff
    str r1, [r4, #PANIC_TYPE]
    str r2, [r4, #PANIC_CPSR]
    cmp r1, #8
    mrsne r3, spsr
    moveq r3, #0
    str r3, [r4, #PANIC_SPSR]
    beq panic_software
    mrc p15, 0, r3, c5, c0, 0
    str r3, [r4, #PANIC_DFSR]
    mrc p15, 0, r3, c6, c0, 0
    str r3, [r4, #PANIC_DFAR]
    mrc p15, 0, r3, c5, c0, 1
    str r3, [r4, #PANIC_IFSR]
    /* The interrupted mode's SP and LR, from that mode with interrupts masked;
     * User mode's are read in System mode. After a call through a register
     * (blx) the LR is the return address in the calling function. */
    mrs r3, spsr
    and r3, r3, #0x1f
    cmp r3, #0x10
    moveq r3, #0x1f
    orr r3, r3, #0xc0
    mrs r2, cpsr
    msr cpsr_c, r3
    mov r3, sp
    mov r6, lr
    msr cpsr_c, r2
    str r3, [r4, #PANIC_SP]
    str r6, [r4, #PANIC_CALLER]

    b panic_validate_frame
panic_software:
    tst r5, #0x100
    bne panic_validate_frame
    /* The common software-abort fallback supplies SP and a raw caller LR. */
    str lr, [r4, #PANIC_EXLR]
    str r0, [r4, #PANIC_SP]
    b panic_stack
panic_validate_frame:
    tst r0, #3
    bne panic_render
    cmp r0, #OSOS_RUNTIME_BASE
    blo panic_render
    ldr r2, =DRAM_END - 56
    cmp r0, r2
    bls panic_copy
    cmp r0, #IRAM_BASE
    blo panic_render
    ldr r2, =IRAM_END - 56
    cmp r0, r2
    bhi panic_render
panic_copy:
    mov r2, #0
1:
    ldr r3, [r0, r2]
    str r3, [r4, r2]
    add r2, r2, #4
    cmp r2, #56
    blo 1b
    mov r3, #1
    str r3, [r4, #PANIC_VALID]
    ldr r1, [r4, #PANIC_TYPE]
    cmp r1, #8
    ldrne r0, [r4, #PANIC_SP]
    bne panic_stack
    add r0, r0, #56
    str r0, [r4, #PANIC_SP]
panic_stack:
    tst r0, #3
    bne panic_render
    mov r5, #0
    add r6, r4, #PANIC_STACK
panic_stack_word:
    cmp r0, #OSOS_RUNTIME_BASE
    blo panic_render
    ldr r2, =DRAM_END - 4
    cmp r0, r2
    bls panic_stack_copy
    cmp r0, #IRAM_BASE
    blo panic_render
    ldr r2, =IRAM_END - 4
    cmp r0, r2
    bhi panic_render
panic_stack_copy:
    ldr r3, [r0], #4
    str r3, [r6], #4
    add r5, r5, #1
    str r5, [r4, #PANIC_STACK_COUNT]
    cmp r5, #PANIC_STACK_WORDS
    blo panic_stack_word
panic_render:
    /* Use the payload's stack in SVC mode, including for faults from FIQ. */
    msr cpsr_c, #0xd3
    ldr sp, =reprise_panic_stack_top
    ldr r0, =reprise_panic_frame
    bl reprise_panic_screen
panic_halt:
    ldr r0, =ADDR_WatchdogRegister_Control
    mov r1, #0
    str r1, [r0]
2:
    b 2b
.size reprise_panic_entry, .-reprise_panic_entry
.ltorg

.section .bss.panic,"aw",%nobits
.balign 8
reprise_panic_entered:
    .space 4
.global reprise_pager_abort
reprise_pager_abort:
    .space 4

.global reprise_panic_frame
reprise_panic_frame:
    .space PANIC_FRAME_BYTES
.balign 8
reprise_panic_stack:
    /* The screen, the report capture and the owner lookup use under 1 KiB. */
    .space 3072
reprise_panic_stack_top:
