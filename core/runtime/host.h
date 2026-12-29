/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
/* One vector per named site and core site, and 16 for raw sites (hooks.c).
 * A vector takes 12 resident bytes. */
#define RVX_HOOK_SLOTS 481

#ifndef __ASSEMBLER__
#include "resident/panic/recovery.h"
#include "runtime.h"

/* The hook sites' tables: hooks.c binds, resident/dispatch.c runs the handlers.
 *
 * CALL: a BL to a function; VTABLE: a method slot; ENTRY: a function's first
 * word, or its first two beyond branch range (IRAM); WORD: a table entry or
 * constant; INSERT: the dispatcher's own branch; BRANCH: a B over a one-word
 * tail-call thunk, handled like a CALL because lr already belongs to the
 * thunk's caller; OBSERVE: the entry of IRQ_Dispatch, whose handlers return
 * before Apple's code runs; JUMP: a function's first word, which jumps to the
 * module's own code through the site's vector, without a dispatch. */
enum { CALL, VTABLE, ENTRY, ENTRY_NORETURN, WORD, INSERT, BRANCH, OBSERVE, JUMP };

/* A slot is free when `hook` is NULL and `retired` is 0. A retired binding
 * left its chain while a walk of that chain ran: it keeps `next` and `fn` for
 * that walk and names the chain in `left`. */
struct binding {
    struct binding *next;

    union {
        struct rvx_package *pkg;
        struct chain *left;
    };
    const struct rvx_hook *hook;
    uint32_t fn;
    int16_t priority;
    uint8_t mode, retired;
};

/* `previous` is the word the site had. Only an ENTRY, ENTRY_NORETURN or OBSERVE
 * chain has `replay`, the code that stands in for the patched words. A far
 * entry's two patched words are `ldr pc, [pc, #-4]` and the vector; replay[1]
 * keeps its second stock word. */
struct chain {
    uint32_t address, kind : 4, argc : 7, copy : 20, far : 1;
    struct binding *head;
    uint32_t original, previous;
    /* The walks inside this chain, and whether one of them may still hold a
     * retired binding of it. */
    uint16_t walkers;
    uint8_t retired;
    uint32_t replay[];
};

/* What a handler gets as `next`. The second word is the value a PUSH site
 * adds, which rv_hook_added reads. `seventh` is Apple's seventh argument:
 * rv_hook_next takes six and hands this one on. */
struct continuation {
    struct binding *binding;
    uint32_t added, original, argc, seventh;
};

extern struct chain *rvx_chains[RVX_HOOK_SLOTS];
extern uint32_t rvx_insert_slot;
uint32_t rvx_dispatch(uint32_t *registers, unsigned slot);
uint32_t rvx_next(const void *context, uint32_t a, uint32_t b, uint32_t c, uint32_t d,
                  uint32_t e, uint32_t f);
/* Ends a walk of a chain that may hold retired bindings. */
void rvx_leave_chain(struct chain *);

struct rvx_host {
    void (*boot)(const void *), (*register_ui)(void *), (*flush)(void), (*reset)(void);
    void (*row)(void *, uint32_t, uint32_t, const void *, uint32_t, uint32_t);
    void (*events)(void *, uint32_t, uint32_t);
    unsigned (*video)(void *, void *, int, const void *, int);
    int (*property)(uint32_t, uint32_t, uintptr_t *);
    unsigned (*visible)(unsigned);
    int (*visibility)(unsigned, unsigned, uint32_t, int, uintptr_t *);
    void (*toggle)(unsigned, unsigned);
    void (*leave_chain)(struct chain *);
    /* On-disk capability record for mounted-volume extension managers. */
    char capability_magic[12];
    uint32_t api, firmware_id;
    int (*indexed_property)(uint32_t, uint32_t, uint32_t, uintptr_t *);
    uint32_t (*stock_view)(uint32_t);
    uint32_t (*visible_locate)(unsigned, uint32_t, uint32_t *);
    void (*refresh_startup)(void);
    void (*library_steps)(int (*skip)(void *), void *arg);
    int (*crash_owner)(const struct panic_frame *, struct reprise_crash_owner *);
    void (*sleep)(void), (*wake)(void); /* around Apple's sleep */
};
/* The runtime's, the first thing in its image. */
extern const struct rvx_host rvx_exports;
#endif
