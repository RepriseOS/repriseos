/* SPDX-License-Identifier: GPL-3.0-only */

#ifndef REPRISE_PANIC_H
#define REPRISE_PANIC_H

/* Shared with panic.S. Offsets are bytes from reprise_panic_frame. */
/* The type the data abort vector passes. */
#define PANIC_DATA_ABORT 4
#define PANIC_EXLR 52
#define PANIC_TYPE 56
#define PANIC_CPSR 60
#define PANIC_SPSR 64
#define PANIC_DFSR 68
#define PANIC_DFAR 72
#define PANIC_IFSR 76
#define PANIC_VALID 80
#define PANIC_SP 84
#define PANIC_CALLER 88
#define PANIC_STACK_COUNT 92
#define PANIC_STACK 96
#define PANIC_STACK_WORDS 12
#define PANIC_RETURN_WORDS 12
#define PANIC_FRAME_BYTES (PANIC_STACK + PANIC_STACK_WORDS * 4 + 12)

#ifndef __ASSEMBLER__
#include <stdint.h>

struct panic_frame {
    uint32_t registers[13];
    uint32_t exception_lr;
    uint32_t type;
    uint32_t cpsr;
    uint32_t spsr;
    uint32_t dfsr;
    uint32_t dfar;
    uint32_t ifsr;
    uint32_t valid;
    uint32_t sp;
    uint32_t caller; /* LR of the interrupted mode on a CPU exception */
    uint32_t stack_count;
    uint32_t stack[PANIC_STACK_WORDS];
    /* Filled by reprise_panic_screen; zero when unknown. */
    uint32_t exception_kind; /* the uncaught C++ exception's kind + 1 */
    uint32_t heap_free, heap_total;
};

struct panic_trace {
    uint32_t return_count;
    /* Code addresses after a call instruction, from up to 1 KiB of stack above sp. */
    uint32_t returns[PANIC_RETURN_WORDS];
};

void reprise_panic_screen(struct panic_frame *frame) __attribute__((noreturn));
/* Turns the backlight on through the PMU; result words go into the crash report. */
void reprise_panic_backlight(uint32_t result[4]);
int reprise_panic_hold_locked(void);
#endif
#endif
