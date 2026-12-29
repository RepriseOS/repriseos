/* SPDX-License-Identifier: GPL-3.0-only */
#include "osos-2.0.5.h"
#include "runtime/host.h"

.syntax unified
.cpu arm926ej-s
.arm
.text
.balign 4

.global rvx_lock
.type rvx_lock,%function
rvx_lock:
    mrs r0, cpsr
    orr r1, r0, #0xc0
    msr cpsr_c, r1
    bx lr
.global rvx_unlock
.type rvx_unlock,%function
rvx_unlock:
    msr cpsr_c, r0
    bx lr

.global rvx_sync
.type rvx_sync,%function
rvx_sync:
    bic r0, r0, #31
1:  mcr p15, 0, r0, c7, c10, 1
    add r0, r0, #32
    cmp r0, r1
    blo 1b
    mov r0, #0
    mcr p15, 0, r0, c7, c10, 4
    mcr p15, 0, r0, c7, c5, 0
    bx lr

/* The boot hashes the runtime and every package: a word per load, MUL for the
 * prime. MUL's first operand differs from its result, as ARMv5 asks. */
.global reprise_hash
.type reprise_hash,%function
reprise_hash:
    push {r4, lr}
    ldr r3, =16777619
    subs r2, r2, #4
    blo 2f
1:  ldr r4, [r1], #4
    and ip, r4, #0xff
    eor r0, r0, ip
    mul r0, r3, r0
    and ip, r4, #0xff00
    eor r0, r0, ip, lsr #8
    mul r0, r3, r0
    and ip, r4, #0xff0000
    eor r0, r0, ip, lsr #16
    mul r0, r3, r0
    eor r0, r0, r4, lsr #24
    subs r2, r2, #4
    mul r0, r3, r0
    bhs 1b
2:  adds r2, r2, #4
    popeq {r4, pc}
3:  ldrb ip, [r1], #1
    eor r0, r0, ip
    subs r2, r2, #1
    mul r0, r3, r0
    bne 3b
    pop {r4, pc}

/* ARM926 section mappings: use the uncached DRAM alias for a read-only section.
 * Clean and invalidate the cached line first so it cannot overwrite the new word. */
.global rvx_write
.type rvx_write,%function
rvx_write:
    mrc p15, 0, r2, c2, c0, 0
    mov r2, r2, lsr #14
    mov r2, r2, lsl #14
    mov r3, r0, lsr #20
    ldr r2, [r2, r3, lsl #2]
    tst r2, #0xc00
    bne 2f
    mcr p15, 0, r0, c7, c14, 1
    mcr p15, 0, r0, c7, c10, 4
    orr r2, r0, #DRAM_UNCACHED_ALIAS
    str r1, [r2]
    b 3f
2:  str r1, [r0]
    mcr p15, 0, r0, c7, c10, 1
3:  mcr p15, 0, r0, c7, c10, 4
    mcr p15, 0, r0, c7, c5, 0
    bx lr

/* The constants of the code above. Behind the vectors they are out of its reach. */
.ltorg

/* One ARM entry per slot. Saving the whole register set also exposes arguments
 * that specific stock call sites keep in callee-saved registers. */
.global rvx_vectors
rvx_vectors:
.rept RVX_HOOK_SLOTS
    push {r0-r12,lr}
    bl .Ldispatch
.endr
.Ldispatch:
    /* The vector saved the original LR. Its own return address identifies its slot. */
    ldr r1, =rvx_vectors+8
    sub r1, lr, r1
    mov r1, r1, lsr #3
    mov r0,sp
    bl rvx_dispatch
    str r0,[sp]
    pop {r0-r12,pc}

/* The fixed pools' entries (runtime/memory/pool.c) are called too often for a vector and
 * its dispatch. They branch here, since the runtime is out of their branch range. The
 * runtime fills in its functions before it patches the entries. */
.global rvx_pool_jumps
rvx_pool_jumps:
.rept 2
    ldr pc, [pc, #-4]
    .word 0
.endr

/* This observation site replaces a store in the middle of the importer.
 * Its caller still owns every register, its return address and NZCV. */
.global rvx_insert_vector
.type rvx_insert_vector,%function
rvx_insert_vector:
    push {r0-r12, lr}
    mov r0, sp
    mrs r2, cpsr
    push {r2,r3}
    ldr r1, =rvx_insert_slot
    ldr r1, [r1]
    bl rvx_dispatch
    pop {r2,r3}
    msr cpsr_f, r2
    pop {r0-r12,lr}
    ldr pc, =(SITE_TrackData_ArtworkId_word + 4)

.section .rodata
.balign 4
.global rvx_trailer
rvx_trailer:
    .word 0,0,0,0
