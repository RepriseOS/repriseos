/* SPDX-License-Identifier: GPL-3.0-only */
#include "runtime/internal.h"
#include "runtime/host.h"
#include "resident/patch.h"
#include "osos.h"
#include "rv_sites.h"
#include "core_sites.h"

/* CALL: a BL to a function; VTABLE: a method slot; ENTRY: a function's first
 * word, or its first two beyond branch range (IRAM); WORD: a table entry or
 * constant; INSERT: the dispatcher's own branch; BRANCH: a B over a one-word
 * tail-call thunk, handled like a CALL because lr already belongs to the
 * thunk's caller; OBSERVE: the entry of IRQ_Dispatch, whose handlers return
 * before Apple's code runs; JUMP: a function's first word, which jumps to the
 * module's own code through the site's vector, without a dispatch. */
enum { CALL, VTABLE, ENTRY, ENTRY_NORETURN, WORD, INSERT, BRANCH, OBSERVE, JUMP };

struct site {
    u32 id, address, word;
    u32 kind : 4, chain : 1, argc : 7, copy : 20;
};
static const struct site named[] = {
#include "site_table.inc"
};
/* Sites outside rv_sites.h: only core hooks bind them. */
static const struct site core_named[] = {
#include "site_table_core.inc"
};

enum {
    NAMED = sizeof named / sizeof named[0],
    CORE_NAMED = sizeof core_named / sizeof core_named[0],
    FIRST_RAW = NAMED + CORE_NAMED,
    SLOTS = RVX_HOOK_SLOTS,
    RAW_POOL = 16,
    BINDINGS = 512,
};

/* The raw sites of all extensions share the vectors past the named sites. A
 * new named row that leaves fewer than RAW_POOL needs a higher RVX_HOOK_SLOTS
 * (host.h). */
_Static_assert(FIRST_RAW + RAW_POOL <= SLOTS, "RVX vectors");

/* A slot is free when `hook` is NULL and `retired` is 0. A retired binding
 * left its chain while a walk of that chain ran: it keeps `next` and `fn` for
 * that walk and names the chain in `left`. */
struct binding {
    struct binding *next;
    union {
        Pkg *pkg;
        struct chain *left;
    };
    const struct rvx_hook *hook;
    u32 fn;
    int16_t priority;
    uint8_t mode, retired;
};

/* A far entry's two patched words are `ldr pc, [pc, #-4]` and the vector;
 * replay[1] keeps its second stock word. */
struct chain {
    u32 address, kind : 4, argc : 7, copy : 20, far : 1;
    struct binding *head;
    u32 original, previous, replay[4], patched;
    /* The walks inside this chain, and whether one of them may still hold a
     * retired binding of it. */
    uint16_t walkers;
    uint8_t retired;
};

enum { BINDING_PAGE = 8 };

static void *binding_pages[BINDINGS / BINDING_PAGE];

extern void rvx_insert_vector(void);
extern const u32 rvx_vectors[][2], __rvx_reserved_start[], __rvx_reserved_end[];

static int reserved(u32 a)
{
    for (const u32 *p = __rvx_reserved_start; p < __rvx_reserved_end; p++)
        if (a - (*p & ~1u) < ((*p & 1) ? 8u : 4u))
            return 1;
    return 0;
}

static int locate(Pkg *p, u32 id, struct site *out)
{
    if (id < 0xffffff00u) {
        for (unsigned i = 0; i < NAMED; i++)
            if (named[i].id == id) {
                *out = named[i];
                return i;
            }
        for (unsigned i = 0; !p && i < CORE_NAMED; i++)
            if (core_named[i].id == id) {
                *out = core_named[i];
                return NAMED + i;
            }
        return -1;
    }
    unsigned index = id - 0xffffff00u;
    if (!p || index >= p->manifest->sites)
        return -1;
    const struct rvx_site *s = p->sites + index;
    if (s->address < OSOS_RUNTIME_BASE || s->address >= OSOS_NATIVE_HEAP_BASE || (s->address & 3) ||
        s->argc > 4 || (s->kind != CALL && s->kind != VTABLE && s->kind != WORD) ||
        (s->kind == CALL && s->expected >> 24 != 0xeb) ||
        (s->kind == WORD && s->argc) || reserved(s->address))
        return -1;
    for (unsigned i = 0; i < NAMED; i++)
        if (named[i].address == s->address)
            return -1;
    for (unsigned i = 0; i < CORE_NAMED; i++) {
        /* Released versions of Folder Sync hold the FAT name site. It is
         * theirs unless the core has bound it (fat_names.c). */
        const struct chain *c = rvx_chains[NAMED + i];
        if (core_named[i].address == s->address &&
            (s->address != SITE_Fat_LongNameContinue_call || (c && c->head)))
            return -1;
    }
    int empty = -1;
    for (unsigned i = FIRST_RAW; i < SLOTS; i++) {
        struct chain *c = rvx_chains[i];
        if (c && c->head && c->address == s->address) {
            if (c->head->pkg != p)
                return -1;
            *out = (struct site){id, s->address, s->expected, s->kind, 0, s->argc, 0};
            return i;
        }
        if ((!c || !c->head) && empty < 0)
            empty = i;
    }
    *out = (struct site){id, s->address, s->expected, s->kind, 0, s->argc, 0};
    return empty;
}

static int owned(Pkg *p, u32 fn)
{
    for (unsigned i = 0; i < p->manifest->modules; i++) {
        struct rvx_module *m = p->modules + i;
        if (m->image && (fn & ~1u) - (uintptr_t)m->image < m->text && (fn & 3) != 2)
            return 1;
    }
    return 0;
}

/* An entry beyond branch range: the replay runs both stock words, which must
 * not read pc, then continues at the third. */
static int prepare_far(struct chain *c, const struct site *s, u32 word, u32 vector)
{
    u32 second = *(volatile u32 *)(s->address + 4);
    if (word != s->word || reserved(s->address + 4) || ((second >> 16) & 15) == 15 ||
        (second & 15) == 15)
        return 0;
    c->far = 1;
    c->replay[0] = word;
    c->replay[1] = second;
    c->replay[2] = 0xe51ff004;
    c->replay[3] = s->address + 8;
    cfw_rvx_sync(c->replay, c->replay + 4);
    c->original = (u32)c->replay;
    c->patched = vector;
    return 1;
}

/* What a handler gets as `next`. The second word is the value a PUSH site
 * adds, which rv_hook_added reads. `seventh` is Apple's seventh argument:
 * rv_hook_next takes six and hands this one on. */
struct continuation {
    struct binding *binding;
    u32 added, original, argc, seventh;
};

/* The chain of the one OBSERVE site. */
static struct chain *observed;

/* Returns the code that runs IRQ_Dispatch. Interrupts stay masked from
 * IRQ_Entry until this returns, so no task binds, unbinds or unloads during
 * the walk. rv_hook_next returns 0 at once. */
static PATCH_ARM __attribute__((used)) u32 observe(u32 frame)
{
    static const struct continuation end = {NULL, 0, 0, 1, 0};
    for (struct binding *b = observed->head; b; b = b->next)
        ((u32(*)(u32, const void *))b->fn)(frame, &end);
    return observed->original;
}

/* The interrupt stack has 512 bytes, which the kernel's services and scheduler
 * share. The handlers' frames are gone before IRQ_Dispatch runs. */
static PATCH_ARM __attribute__((naked)) void observe_entry(void)
{
    __asm__("push {r0, lr}\n"
            "bl observe\n"
            "mov ip, r0\n"
            "pop {r0, lr}\n"
            "bx ip\n");
}

/* A far entry lies outside DRAM, in uncached writable IRAM. The vector word
 * goes first, so the first word never jumps through a stale one. Lock held. */
static void write_far(u32 address, u32 first, u32 second)
{
    volatile u32 *w = (volatile u32 *)address;
    w[1] = second;
    w[0] = first;
    cfw_rvx_sync((const void *)address, (const void *)(address + 8));
}

static int prepare(struct chain *c, const struct site *s, unsigned slot, u32 fn)
{
    u32 word = *(volatile u32 *)s->address;
    int ours = reserved(s->address);
    if (word != s->word && !ours)
        return 0;
    u32 vector = (u32)rvx_vectors[slot];
    u32 branch = ((vector - s->address - 8) >> 2) & 0xffffff;
    c->address = s->address;
    c->kind = s->kind;
    c->argc = s->argc;
    c->copy = s->copy;
    c->previous = word;
    c->original = 0;
    c->far = 0;
    switch (s->kind) {
    case OBSERVE:
        observed = c;
        return prepare_far(c, s, word, (u32)observe_entry);
    case INSERT:
        rvx_insert_slot = slot;
        c->patched =
            0xea000000 | ((((u32)rvx_insert_vector - s->address - 8) >> 2) & 0xffffff);
        break;
    case WORD:
        /* Named word slots may overlay Reprise's version of the same table
         * entry or constant. A two-word firmware jump must stay intact. */
        if (ours) {
            for (const u32 *r = __rvx_reserved_start; r < __rvx_reserved_end; r++)
                if ((*r & 1) && s->address - (*r & ~1u) < 8)
                    return 0;
        }
        c->patched = fn;
        break;
    case CALL:
        if (word >> 24 == 0xeb)
            c->original = s->address + 8 + ((int32_t)(word << 8) >> 6);
        else if ((word & 0xfffffff0) != 0xe12fff30 && (word != s->word || s->chain))
            return 0;
        c->patched = 0xeb000000 | branch;
        break;
    case BRANCH:
        if (word >> 24 != 0xea)
            return 0;
        c->original = s->address + 8 + ((int32_t)(word << 8) >> 6);
        c->patched = 0xea000000 | branch;
        break;
    case JUMP:
        /* Nothing runs the vector until the entry branches to it. */
        if (word != s->word)
            return 0;
        cfw_rvx_write(vector + 4, fn);
        cfw_rvx_write(vector, 0xe51ff004);
        c->patched = 0xea000000 | branch;
        break;
    case VTABLE:
        c->original = word;
        c->patched = vector;
        break;
    case ENTRY:
    case ENTRY_NORETURN:
        if (vector - s->address - 8 + 0x2000000 >= 0x4000000)
            return prepare_far(c, s, word, vector);
        if (ours && word == 0xe51ff004)
            c->original = *(volatile u32 *)(s->address + 4);
        else if (word == s->word) {
            c->replay[0] = word;
            c->replay[1] = 0xe51ff004;
            c->replay[2] = s->address + 4;
            cfw_rvx_sync(c->replay, c->replay + 3);
            c->original = (u32)c->replay;
        } else
            return 0;
        c->patched = 0xea000000 | branch;
        break;
    default:
        return 0;
    }
    return 1;
}

/* Publish cold storage under the hook lock, but let the native allocator run
 * outside our critical section. Another caller can populate the same slot. */
static int grow(void *volatile *slot, u32 bytes)
{
    void *storage = osos_import_alloc(bytes);
    u32 irq = cfw_rvx_lock();
    if (!*slot && storage) {
        *slot = storage;
        storage = NULL;
    }
    int available = *slot != NULL;
    cfw_rvx_unlock(irq);
    if (storage)
        osos_import_free(storage);
    return available;
}

/* The package other than `p` whose binding holds raw site `id`, or NULL. */
static Pkg *raw_holder(Pkg *p, u32 id)
{
    unsigned index = id - 0xffffff00u;
    if (id < 0xffffff00u || !p || index >= p->manifest->sites)
        return NULL;
    for (unsigned i = FIRST_RAW; i < SLOTS; i++) {
        struct chain *c = rvx_chains[i];
        if (c && c->head && c->address == p->sites[index].address && c->head->pkg != p)
            return c->head->pkg;
    }
    return NULL;
}

/* Core hooks have no owning extension and use only named sites. A refusal
 * sets *failure, when given, to RVX_FAIL_CONFLICT with the extension holding
 * the site in *holder (NULL for the core) or to RVX_FAIL_SITE_MISMATCH. */
static int bind_hook(Pkg *p, const struct rvx_hook *h, int *failure, Pkg **holder)
{
    if (!h || h->reserved || h->mode > 1)
        return BAD_ARGUMENT;
retry:;
    struct site s;
    u32 irq = cfw_rvx_lock();
    int slot = locate(p, h->site, &s), result = BAD_SITE;
    if (slot < 0) {
        Pkg *other = raw_holder(p, h->site);
        if (other && failure) {
            *failure = RVX_FAIL_CONFLICT;
            *holder = other;
        }
        goto done;
    }
    result = BAD_ARGUMENT;
    if ((s.kind == WORD || s.kind == JUMP) && !h->mode)
        goto done;
    if (s.kind != WORD && p && !owned(p, h->value))
        goto done;
    if (s.kind == OBSERVE && h->mode)
        goto done;
    struct chain *c = rvx_chains[slot];
    if (!c) {
        cfw_rvx_unlock(irq);
        if (grow(&rvx_chains[slot], sizeof *c))
            goto retry;
        return NO_MEMORY;
    }
    struct binding **insert = &c->head;
    for (struct binding *b = c->head; b; b = b->next) {
        if (b->pkg == p && b->fn == h->value) {
            result = ALREADY_BOUND;
            goto done;
        }
        if (!s.chain || h->mode || b->mode) {
            if (failure && b->pkg != p) {
                *failure = RVX_FAIL_CONFLICT;
                *holder = b->pkg;
            }
            result = CONFLICT;
            goto done;
        }
        if (b->priority <= h->priority)
            insert = &b->next;
    }
    struct binding *b = NULL;
    for (unsigned page = 0; page < BINDINGS / BINDING_PAGE && !b; page++) {
        struct binding *first = binding_pages[page];
        if (!first) {
            cfw_rvx_unlock(irq);
            if (grow(&binding_pages[page], BINDING_PAGE * sizeof *b))
                goto retry;
            return NO_MEMORY;
        }
        for (unsigned i = 0; i < BINDING_PAGE; i++)
            if (!first[i].hook && !first[i].retired) {
                b = first + i;
                break;
            }
    }
    if (!b) {
        result = NO_MEMORY;
        goto done;
    }
    int first = !c->head;
    if (first && !prepare(c, &s, slot, h->value)) {
        if (failure)
            *failure = RVX_FAIL_SITE_MISMATCH;
        result = CONFLICT;
        goto done;
    }
    *b = (struct binding){*insert, {p}, h, h->value, h->priority, h->mode, 0};
    *insert = b;
    if (first && c->far)
        write_far(s.address, 0xe51ff004, c->patched);
    else if (first)
        cfw_rvx_write(s.address, c->patched);
    result = OK;
done:
    cfw_rvx_unlock(irq);
    return result;
}

int rvx_bind_reason(Pkg *p, const struct rvx_hook *h)
{
    int failure = RVX_RUNNING;
    Pkg *holder = NULL;
    int status = p ? bind_hook(p, h, &failure, &holder) : BAD_ARGUMENT;
    if (status == NO_MEMORY)
        failure = RVX_FAIL_NO_MEMORY;
    if (status != OK && failure != RVX_RUNNING) {
        p->failure = (uint8_t)failure;
        p->holder = holder;
    }
    return status;
}

int rvx_bind(Pkg *p, const struct rvx_hook *h)
{
    return p ? bind_hook(p, h, NULL, NULL) : BAD_ARGUMENT;
}

int rvx_bind_core(const struct rvx_hook *h)
{
    return bind_hook(NULL, h, NULL, NULL);
}

static void remove_binding(struct chain *c, struct binding **it)
{
    struct binding *b = *it;
    *it = b->next;
    b->hook = NULL;
    if (c->walkers) {
        b->retired = c->retired = 1;
        b->left = c;
    }
    if (c->head)
        return;
    volatile u32 *w = (volatile u32 *)c->address;
    if (c->far && w[0] == 0xe51ff004 && w[1] == c->patched)
        write_far(c->address, c->previous, c->replay[1]);
    else if (!c->far && w[0] == c->patched)
        cfw_rvx_write(c->address, c->previous);
}

/* Removes a hook rvx_bind_core bound. */
void rvx_unbind_core(const struct rvx_hook *h)
{
    u32 irq = cfw_rvx_lock();
    struct site site;
    int slot = locate(NULL, h->site, &site);
    struct chain *c = slot < 0 ? NULL : rvx_chains[slot];
    for (struct binding **it = c ? &c->head : NULL; it && *it; it = &(*it)->next)
        if (!(*it)->pkg && (*it)->fn == h->value) {
            remove_binding(c, it);
            break;
        }
    cfw_rvx_unlock(irq);
}

/* 1 when `h` is one of the hooks a loaded module of `p` declares. */
static int declared(Pkg *p, const struct rvx_hook *h)
{
    for (unsigned j = 0; j < p->manifest->modules; j++) {
        const struct rvx_descriptor *d = p->modules[j].desc;
        if (d && (uintptr_t)h - (uintptr_t)d->hooks < d->count * sizeof *h)
            return 1;
    }
    return 0;
}

/* Only hooks bound through hook_bind unbind; a module's declared ones stay
 * until it unloads. */
int rvx_unbind(Pkg *p, const struct rvx_hook *h)
{
    if (!p || !h)
        return BAD_ARGUMENT;
    if (declared(p, h))
        return NOT_BOUND;
    /* The binding of this site and handler, whatever struct named them. */
    u32 irq = cfw_rvx_lock();
    struct site site;
    int slot = locate(p, h->site, &site), result = slot < 0 ? BAD_SITE : NOT_BOUND;
    struct chain *c = slot < 0 ? NULL : rvx_chains[slot];
    for (struct binding **it = c ? &c->head : NULL; it && *it; it = &(*it)->next)
        if ((*it)->pkg == p && (*it)->fn == h->value && !declared(p, (*it)->hook)) {
            remove_binding(c, it);
            result = OK;
            break;
        }
    cfw_rvx_unlock(irq);
    return result;
}

void rvx_remove_hooks(Pkg *p, const struct rvx_module *m)
{
    u32 irq = cfw_rvx_lock();
    for (unsigned i = 0; i < SLOTS; i++) {
        struct chain *c = rvx_chains[i];
        if (!c)
            continue;
        for (struct binding **it = &c->head; *it;) {
            struct binding *b = *it;
            if (b->pkg == p && ((u32)b->hook - (u32)m->image < m->size ||
                                (b->fn & ~1u) - (u32)m->image < m->text))
                remove_binding(c, it);
            else
                it = &b->next;
        }
    }
    cfw_rvx_unlock(irq);
}

typedef u32 (*Fn)(u32, u32, u32, u32, u32, u32, u32, u32);

static PATCH_ARM __attribute__((optimize("no-optimize-sibling-calls"))) u32
invoke(const struct continuation *ctx, u32 args[8])
{
    struct binding *b = ctx->binding;
    while (b && b->retired)
        b = b->next;
    u32 fn = ctx->original;
    struct continuation next;
    if (b) {
        next = (struct continuation){b->next, ctx->added, ctx->original, ctx->argc,
                                     ctx->seventh};
        fn = b->fn;
        for (unsigned i = 7; i > ctx->argc; i--)
            args[i] = args[i - 1];
        args[ctx->argc] = (u32)&next;
    }
    return fn ? ((Fn)fn)(args[0], args[1], args[2], args[3], args[4], args[5], args[6],
                         args[7])
              : 0;
}

u32 rvx_next(const void *ctx, u32 a, u32 b, u32 c, u32 d, u32 e, u32 f)
{
    u32 args[] = {a, b, c, d, e, f, ((const struct continuation *)ctx)->seventh, 0};
    return invoke(ctx, args);
}

/* Runs a walk of `c` that began under the lock with `c->walkers` raised; `c`
 * is NULL for a site without bindings.
 *
 * Only a walk of `c` can hold a pointer to a binding of `c`: in its
 * continuations, or through the `next` of a binding retired from `c` earlier.
 * Bindings never link across chains. A binding removed while `c` has no walk
 * is free at once. One removed during a walk stays retired until the last
 * walk of `c` leaves, which frees every retired binding of `c` together, so
 * no retired `next` outlives the slot it names. A task that stays inside
 * another chain keeps nothing of `c` reserved: the UI task inside
 * UI_ProcessMessage, the USB task inside USB_RunDeviceLoop for a whole
 * connection, a task blocked in a disk or audio filter. A walk that never
 * returns reserves only the bindings later removed from its own chain. */
static u32 walk(const struct continuation *ctx, u32 args[8], struct chain *c)
{
    u32 result = invoke(ctx, args);
    if (!c)
        return result;
    u32 irq = cfw_rvx_lock();
    if (!--c->walkers && c->retired) {
        c->retired = 0;
        for (unsigned page = 0; page < BINDINGS / BINDING_PAGE; page++) {
            struct binding *first = binding_pages[page];
            for (unsigned i = 0; first && i < BINDING_PAGE; i++)
                if (first[i].retired && first[i].left == c)
                    first[i].retired = 0;
        }
    }
    cfw_rvx_unlock(irq);
    return result;
}

u32 rvx_dispatch(u32 *regs, unsigned slot)
{
    struct chain *c = rvx_chains[slot];
    unsigned argc = c->argc & 15, stack = c->argc >> 4;
    u32 copy = c->copy, args[8];
    args[4] = args[5] = args[6] = args[7] = 0;
    for (unsigned i = 0; i < 4; i++) {
        unsigned r = (copy >> (4 * i)) & 15;
        args[i] = regs[r ? r : i];
    }
    for (unsigned i = 0; i < stack; i++)
        args[4 + i] = regs[14 + i];
    u32 irq = cfw_rvx_lock();
    c->walkers++;
    struct continuation ctx = {c->head, copy >> 16 ? regs[copy >> 16] : 0, c->original,
                               argc, args[6]};
    if (c->kind == CALL && (c->previous & 0xfffffff0) == 0xe12fff30)
        ctx.original = regs[c->previous & 15];
    cfw_rvx_unlock(irq);
    return walk(&ctx, args, c);
}

u32 rvx_site_call(u32 id, u32 a, u32 b, u32 c)
{
    struct site s;
    u32 args[8] = {a, b, c};
    u32 irq = cfw_rvx_lock();
    int slot = locate(NULL, id, &s);
    if (slot < 0 || s.kind != CALL || s.word >> 24 != 0xeb || s.argc > 3) {
        cfw_rvx_unlock(irq);
        return 0;
    }
    struct chain *chain = rvx_chains[slot];
    if (chain)
        chain->walkers++;
    struct continuation ctx = {chain ? chain->head : NULL, 0,
                               s.address + 8 + ((int32_t)(s.word << 8) >> 6), s.argc & 15, 0};
    cfw_rvx_unlock(irq);
    return walk(&ctx, args, chain);
}

int rvx_site_argc(u32 id)
{
    for (unsigned i = 0; i < NAMED; i++)
        if (named[i].id == id)
            return named[i].kind == WORD || named[i].kind == INSERT ||
                           named[i].kind == JUMP ||
                           named[i].kind == OBSERVE ||
                           named[i].kind == ENTRY_NORETURN
                       ? -1
                       : (int)named[i].argc;
    return -1;
}
