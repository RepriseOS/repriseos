/* SPDX-License-Identifier: GPL-3.0-only */
/* The hook dispatcher. The vectors of arm.S reach it for every hooked call of
 * Apple's code; core/runtime/hooks/hooks.c binds the handlers. */

#include "runtime/host.h"
#include "patch.h"

typedef uint32_t (*Fn)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t,
                       uint32_t, uint32_t);

/* Every hooked call runs these, so they are ARM code with the lock inline.
 * peephole2 would join loads into LDRD, which needs an 8-byte aligned stack. */
#define DISPATCH                                                                       \
    PATCH_ARM                                                                          \
    __attribute__((optimize("O2", "no-optimize-sibling-calls", "no-peephole2")))
#define DISPATCH_INLINE static inline __attribute__((always_inline, target("arm")))

DISPATCH_INLINE uint32_t mask(void)
{
    uint32_t cpsr, masked;
    __asm__ volatile("mrs %0, cpsr\n\torr %1, %0, #0xc0\n\tmsr cpsr_c, %1"
                     : "=&r"(cpsr), "=r"(masked)
                     :
                     : "memory");
    return cpsr;
}

DISPATCH_INLINE void unmask(uint32_t cpsr)
{
    __asm__ volatile("msr cpsr_c, %0" : : "r"(cpsr) : "memory");
}

/* Calls the handler of `b`, or `original` past the last one. A handler finds
 * `next` behind the site's arguments and what followed them behind `next`. */
DISPATCH_INLINE uint32_t call(const struct binding *b, uint32_t args[8], uint32_t added,
                              uint32_t original, uint32_t argc, uint32_t seventh)
{
    struct continuation next;
    uint32_t fn = original;
    if (b) {
        next = (struct continuation){b->next, added, original, argc, seventh};
        fn = b->fn;
        unsigned i = 7;
        if (argc <= 4) {
            args[7] = args[6];
            args[6] = args[5];
            args[5] = args[4];
            i = 4;
        }
        for (; i > argc; i--)
            args[i] = args[i - 1];
        args[argc] = (uint32_t)&next;
    }
    return fn ? ((Fn)fn)(args[0], args[1], args[2], args[3], args[4], args[5], args[6],
                         args[7])
              : 0;
}

/* What rv_hook_next is in extensions. */
DISPATCH uint32_t rvx_next(const void *context, uint32_t a, uint32_t b, uint32_t c,
                           uint32_t d, uint32_t e, uint32_t f)
{
    const struct continuation *ctx = context;
    uint32_t args[] = {a, b, c, d, e, f, ctx->seventh, 0};
    const struct binding *it = ctx->binding;
    while (it && it->retired)
        it = it->next;
    return call(it, args, ctx->added, ctx->original, ctx->argc, ctx->seventh);
}

DISPATCH uint32_t rvx_dispatch(uint32_t *regs, unsigned slot)
{
    struct chain *c = rvx_chains[slot];
    unsigned stack = c->argc >> 4;
    uint32_t copy = c->copy, args[8];
    for (unsigned i = 0; i < 4; i++)
        args[i] = regs[i];
    for (unsigned i = 0, r = copy; r & 0xffff; i++, r >>= 4)
        if (r & 15)
            args[i] = regs[r & 15];
    args[4] = args[5] = args[6] = args[7] = 0;
    for (unsigned i = 0; i < stack; i++)
        args[4 + i] = regs[14 + i];
    uint32_t irq = mask();
    uint32_t original = c->original;
    if ((c->previous & 0xfffffff0) == 0xe12fff30 && c->kind == CALL)
        original = regs[c->previous & 15];
    c->walkers++;
    const struct binding *head = c->head;
    unmask(irq);
    uint32_t result = call(head, args, copy >> 16 ? regs[copy >> 16] : 0, original,
                           c->argc & 15, args[6]);
    irq = mask();
    if (c->retired) {
        unmask(irq);
        rvx_leave_chain(c);
        return result;
    }
    c->walkers--;
    unmask(irq);
    return result;
}
