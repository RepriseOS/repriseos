/* SPDX-License-Identifier: GPL-3.0-only */

/* The division helpers GCC calls, answered by the firmware's routines. rv.mk links this
 * file into every module ahead of libgcc and keeps the helpers the module calls.
 *
 * A zero divisor ends in Runtime_Panic there. It gives libgcc's result here: 0 for 0 / 0,
 * the largest value of the numerator's sign for anything else. */

    .syntax unified
    .arm

/* Runtime_UDivMod and Runtime_IDivMod return with mov pc, lr, which leaves a Thumb caller
 * in ARM state. The quotient comes back in r0 and the remainder in r1. */
    .section .text.__aeabi_uidivmod, "ax", %progbits
    .align 2
    .global __udivsi3, __aeabi_uidiv, __aeabi_uidivmod
    .type __udivsi3, %function
    .type __aeabi_uidiv, %function
    .type __aeabi_uidivmod, %function
__udivsi3:
__aeabi_uidiv:
__aeabi_uidivmod:
    cmp r1, #0
    beq 1f
    push {r3, lr}
    ldr ip, 2f
    blx ip
    pop {r3, pc}
1:  cmp r0, #0
    mvnne r0, #0
    bx lr
2:  .word Runtime_UDivMod
    .size __aeabi_uidivmod, . - __aeabi_uidivmod

    .section .text.__aeabi_idivmod, "ax", %progbits
    .align 2
    .global __divsi3, __aeabi_idiv, __aeabi_idivmod
    .type __divsi3, %function
    .type __aeabi_idiv, %function
    .type __aeabi_idivmod, %function
__divsi3:
__aeabi_idiv:
__aeabi_idivmod:
    cmp r1, #0
    beq 1f
    push {r3, lr}
    ldr ip, 2f
    blx ip
    pop {r3, pc}
1:  cmp r0, #0
    mvngt r0, #0x80000000
    movlt r0, #0x80000000
    bx lr
2:  .word Runtime_IDivMod
    .size __aeabi_idivmod, . - __aeabi_idivmod

/* The 64-bit routines return to ARM and Thumb callers: quotient in r0:r1, remainder in
 * r2:r3. */
    .section .text.__aeabi_uldivmod, "ax", %progbits
    .align 2
    .global __aeabi_uldivmod
    .type __aeabi_uldivmod, %function
__aeabi_uldivmod:
    orrs ip, r2, r3
    ldrne pc, 1f
    orrs ip, r0, r1
    mvnne r0, #0
    mvnne r1, #0
    bx lr
1:  .word Runtime_UDiv64
    .size __aeabi_uldivmod, . - __aeabi_uldivmod

    .section .text.__aeabi_ldivmod, "ax", %progbits
    .align 2
    .global __aeabi_ldivmod
    .type __aeabi_ldivmod, %function
__aeabi_ldivmod:
    orrs ip, r2, r3
    ldrne pc, 2f
    cmp r1, #0
    blt 1f
    orrs ip, r0, r1
    mvnne r0, #0
    mvnne r1, #0x80000000
    bx lr
1:  mov r0, #0
    mov r1, #0x80000000
    bx lr
2:  .word Runtime_IDiv64
    .size __aeabi_ldivmod, . - __aeabi_ldivmod
