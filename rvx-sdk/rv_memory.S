/* SPDX-License-Identifier: GPL-3.0-only */

/* memcpy, memmove, memset and memcmp with the firmware's routines, for extensions and the
 * core runtime. The routines return with mov pc, lr, which leaves a Thumb caller in ARM
 * state. */

    .syntax unified
    .arm

/* One routine serves both names: Runtime_Memmove takes three instructions more than
 * Runtime_Memcpy. It leaves another value than the destination in r0. */
    .section .text.memmove, "ax", %progbits
    .align 2
    .global memcpy, memmove
    .type memcpy, %function
    .type memmove, %function
memcpy:
memmove:
    push {r0, lr}
    ldr ip, 1f
    blx ip
    pop {r0, pc}
1:  .word Runtime_Memmove
    .size memmove, . - memmove

/* Runtime_Memset takes the byte count ahead of the value. */
    .section .text.memset, "ax", %progbits
    .align 2
    .global memset
    .type memset, %function
memset:
    push {r0, lr}
    mov ip, r1
    mov r1, r2
    mov r2, ip
    ldr ip, 1f
    blx ip
    pop {r0, pc}
1:  .word Runtime_Memset
    .size memset, . - memset

    .section .text.memcmp, "ax", %progbits
    .align 2
    .global memcmp
    .type memcmp, %function
memcmp:
    push {r3, lr}
    ldr ip, 1f
    blx ip
    pop {r3, pc}
1:  .word Runtime_Memcmp
    .size memcmp, . - memcmp
