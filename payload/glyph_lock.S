/* SPDX-License-Identifier: GPL-3.0-only */
.syntax unified
.arm
.text
.align 2

.global task_begin_native
.type task_begin_native,%function
task_begin_native:
    push {r4, r5, lr}
    sub sp, sp, #36
    ldr pc, =0x0803d12c
.size task_begin_native, . - task_begin_native

.global task_end_native
.type task_end_native,%function
task_end_native:
    push {r4, lr}
    sub sp, sp, #40
    ldr pc, =0x0803d06c
.size task_end_native, . - task_end_native
