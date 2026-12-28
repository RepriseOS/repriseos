/* SPDX-License-Identifier: GPL-3.0-only */
#include "runtime/internal.h"
#include "runtime/host.h"
#include "runtime/loader/manifest_lists.h"
#include "runtime/loader/package.h"
#include "resident/patch.h"
#include "osos.h"
#include "rv_sites.h"
#include "core_sites.h"
#include "rv_api.h"
#include "rvx_sites.h"

/* A site as the code below uses it. `check` is the CHECK of a named site's stock
 * word, and the whole word a raw site expects. */
struct site {
    u32 address;
    u32 kind : 4, chain : 1, argc : 7, copy : 20;
    u32 check;
};

/* The rows of site_table.inc, then those of site_table_core.inc, which only
 * core hooks bind: ids, places and checks have one entry per row. `at` counts
 * words from the start of DRAM, or from IRAM_AT for IRAM. `calling` is an index
 * of callings (tools/recipe/rvx_sites.py). */
struct place {
    u32 at : 22, kind : 4, chain : 1, calling : 5;
};

enum {
    NAMED = RVX_NAMED_SITES,
    CORE_NAMED = RVX_CORE_SITES,
    FIRST_RAW = NAMED + CORE_NAMED,
    SLOTS = RVX_HOOK_SLOTS,
    RAW_POOL = 16,
    IRAM_AT = 0x300000,
};

#define CHECK(word) (((word) ^ (word) >> 16) & 0xffffu)
#define AT(address)                                                                      \
    ((address) < IRAM_BASE ? ((address)-OSOS_RUNTIME_BASE) / 4                           \
                           : ((address)-IRAM_BASE) / 4 + IRAM_AT)
#define ADDRESS(at)                                                                      \
    ((at) < IRAM_AT ? OSOS_RUNTIME_BASE + (at)*4u : IRAM_BASE + ((at)-IRAM_AT) * 4u)

static const struct {
    uint8_t argc;
    u32 copy;
} callings[] = {RVX_CALLINGS};
_Static_assert(sizeof callings / sizeof callings[0] <= 32, "place.calling");

#define SITE(id, address, word, kind, chain, calling)                                    \
    _Static_assert(AT(address) < 1u << 22 && ADDRESS(AT(address)) == (address), #id);
#include "rvx_sites.inc"
#undef SITE
#define SITE(id, address, word, kind, chain, calling) id,
static const u32 ids[] = {
#include "rvx_sites.inc"
};
#undef SITE
#define SITE(id, address, word, kind, chain, calling) {AT(address), kind, chain, calling},
static const struct place places[] = {
#include "rvx_sites.inc"
};
#undef SITE
#define SITE(id, address, word, kind, chain, calling) CHECK(word),
static const uint16_t checks[] = {
#include "rvx_sites.inc"
};
#undef SITE

/* The raw sites of all extensions share the vectors past the named sites. A
 * new named row that leaves fewer than RAW_POOL needs a higher RVX_HOOK_SLOTS
 * (host.h). */
_Static_assert(FIRST_RAW + RAW_POOL <= SLOTS, "RVX vectors");

/* A page fills a heap block of 256 bytes with its header. */
enum { PAGE_BINDINGS = 12, MOST_PAGES = 48 };

static struct binding_page {
    struct binding_page *next;
    struct binding bindings[PAGE_BINDINGS];
} *binding_pages;

/* The room for new chains, which stay until the restart. */
enum { CHAIN_ROOM = 504 };
static uint8_t *chain_room;
static u32 chain_left;

extern void rvx_insert_vector(void);
extern const u32 rvx_vectors[][2], __rvx_reserved_start[], __rvx_reserved_end[];

static int reserved(u32 a)
{
    for (const u32 *p = __rvx_reserved_start; p < __rvx_reserved_end; p++)
        if (a - (*p & ~1u) < ((*p & 1) ? 8u : 4u))
            return 1;
    return 0;
}

/* A BL, also one with a condition. */
static int is_call(u32 word)
{
    return (word >> 24 & 15) == 11 && word >> 28 != 15;
}

static u32 address_of(unsigned row)
{
    return ADDRESS(places[row].at);
}

/* The row of site `id` among the first `rows`, -1 without one. */
static int row_of(u32 id, unsigned rows)
{
    for (unsigned i = 0; i < rows; i++)
        if (ids[i] == id)
            return i;
    return -1;
}

static int locate(Pkg *p, u32 id, struct site *out)
{
    if (id < 0xffffff00u) {
        int row = row_of(id, p ? NAMED : NAMED + CORE_NAMED);
        if (row >= 0) {
            const struct place *at = places + row;
            *out = (struct site){address_of(row), at->kind, at->chain,
                                 callings[at->calling].argc, callings[at->calling].copy,
                                 checks[row]};
        }
        return row;
    }
    unsigned index = id - 0xffffff00u;
    if (!p || index >= p->manifest->sites)
        return -1;
    const struct rvx_site *s = p->sites + index;
    if (s->address < OSOS_RUNTIME_BASE || s->address >= OSOS_NATIVE_HEAP_BASE ||
        (s->address & 3) || s->argc > 4 ||
        (s->kind != CALL && s->kind != VTABLE && s->kind != WORD) ||
        (s->kind == CALL && !is_call(s->expected)) || (s->kind == WORD && s->argc) ||
        reserved(s->address))
        return -1;
    for (unsigned i = 0; i < NAMED + CORE_NAMED; i++) {
        /* Released versions of Folder Sync hold the FAT name site. It is
         * theirs unless the core has bound it (fat_names.c). */
        const struct chain *c = i < NAMED ? NULL : rvx_chains[i];
        if (address_of(i) == s->address &&
            (i < NAMED || s->address != SITE_Fat_LongNameContinue_call || (c && c->head)))
            return -1;
    }
    struct rvx_lists lists;
    rvx_package_lists(p, &lists);
    u32 stack = rvx_lists_raw(&lists, index) & RVX_RAW_STACK;
    *out = (struct site){s->address, s->kind, 0, s->argc | stack << 4, 0, s->expected};
    int empty = -1;
    for (unsigned i = FIRST_RAW; i < SLOTS; i++) {
        struct chain *c = rvx_chains[i];
        if (c && c->head && c->address == s->address)
            return c->head->pkg == p ? (int)i : -1;
        if ((!c || !c->head) && empty < 0)
            empty = i;
    }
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
static int prepare_far(struct chain *c, const struct site *s, u32 word)
{
    u32 second = *(volatile u32 *)(s->address + 4);
    if (CHECK(word) != s->check || reserved(s->address + 4) || ((second >> 16) & 15) == 15 ||
        (second & 15) == 15)
        return 0;
    c->far = 1;
    c->replay[0] = word;
    c->replay[1] = second;
    c->replay[2] = 0xe51ff004;
    c->replay[3] = s->address + 8;
    cfw_rvx_sync(c->replay, c->replay + 4);
    c->original = (u32)c->replay;
    return 1;
}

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

static int replayed(u32 kind)
{
    return kind == ENTRY || kind == ENTRY_NORETURN || kind == OBSERVE;
}

/* What the word of a bound site holds, for a far entry its second one. `fn` is
 * the handler, which a WORD site holds itself. */
static u32 patched(const struct chain *c, unsigned slot, u32 fn)
{
    u32 to = (u32)rvx_vectors[slot], branch = 0xea000000;
    if (c->far)
        return c->kind == OBSERVE ? (u32)observe_entry : to;
    if (c->kind == WORD)
        return fn;
    if (c->kind == VTABLE)
        return to;
    if (c->kind == INSERT)
        to = (u32)rvx_insert_vector;
    if (c->kind == CALL) /* a call with a condition keeps it */
        branch = is_call(c->previous) ? c->previous & 0xff000000 : 0xeb000000;
    return branch | (((to - c->address - 8) >> 2) & 0xffffff);
}

static int prepare(struct chain *c, const struct site *s, unsigned slot, u32 fn)
{
    u32 word = *(volatile u32 *)s->address;
    int ours = reserved(s->address);
    int stock = (slot < FIRST_RAW ? CHECK(word) : word) == s->check;
    if (!stock && !ours)
        return 0;
    u32 vector = (u32)rvx_vectors[slot];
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
        return prepare_far(c, s, word);
    case INSERT:
        rvx_insert_slot = slot;
        break;
    case WORD:
        /* Named word slots may overlay Reprise's version of the same table
         * entry or constant. A two-word firmware jump must stay intact. */
        if (ours) {
            for (const u32 *r = __rvx_reserved_start; r < __rvx_reserved_end; r++)
                if ((*r & 1) && s->address - (*r & ~1u) < 8)
                    return 0;
        }
        break;
    case CALL:
        if (is_call(word))
            c->original = s->address + 8 + ((int32_t)(word << 8) >> 6);
        else if ((word & 0xfffffff0) != 0xe12fff30 && (!stock || s->chain))
            return 0;
        break;
    case BRANCH:
        if (word >> 24 != 0xea)
            return 0;
        c->original = s->address + 8 + ((int32_t)(word << 8) >> 6);
        break;
    case JUMP:
        /* Nothing runs the vector until the entry branches to it. */
        if (!stock)
            return 0;
        cfw_rvx_write(vector + 4, fn);
        cfw_rvx_write(vector, 0xe51ff004);
        break;
    case VTABLE:
        c->original = word;
        break;
    case ENTRY:
    case ENTRY_NORETURN:
        if (vector - s->address - 8 + 0x2000000 >= 0x4000000)
            return prepare_far(c, s, word);
        if (ours && word == 0xe51ff004)
            c->original = *(volatile u32 *)(s->address + 4);
        else if (stock) {
            c->replay[0] = word;
            c->replay[1] = 0xe51ff004;
            c->replay[2] = s->address + 4;
            cfw_rvx_sync(c->replay, c->replay + 3);
            c->original = (u32)c->replay;
        } else
            return 0;
        break;
    default:
        return 0;
    }
    return 1;
}

/* Adds storage under the hook lock, but lets Apple's allocator run outside of it.
 * A task that lost the race to another keeps nothing. */
static int grow_chains(void)
{
    void *room = osos_import_alloc(CHAIN_ROOM);
    if (!room)
        return 0;
    u32 irq = cfw_rvx_lock();
    if (chain_left < sizeof(struct chain) + 4 * sizeof(u32)) {
        chain_room = room;
        chain_left = CHAIN_ROOM;
        room = NULL;
    }
    cfw_rvx_unlock(irq);
    if (room)
        osos_import_free(room);
    return 1;
}

static int grow_bindings(void)
{
    struct binding_page *page = osos_import_alloc(sizeof *page);
    if (!page)
        return 0;
    u32 irq = cfw_rvx_lock();
    page->next = binding_pages;
    binding_pages = page;
    cfw_rvx_unlock(irq);
    return 1;
}

/* A free binding; NULL without one, *pages the pages then. Lock held. */
static struct binding *free_binding(unsigned *pages)
{
    *pages = 0;
    for (struct binding_page *page = binding_pages; page; page = page->next, ++*pages)
        for (unsigned i = 0; i < PAGE_BINDINGS; i++)
            if (!page->bindings[i].hook && !page->bindings[i].retired)
                return page->bindings + i;
    return NULL;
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
    if (!h || h->reserved ||
        (h->mode != RV_HOOK_MODE_FILTER && h->mode != RV_HOOK_MODE_REPLACE))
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
    if ((s.kind == WORD || s.kind == JUMP) && h->mode == RV_HOOK_MODE_FILTER)
        goto done;
    if (s.kind != WORD && p && !owned(p, h->value))
        goto done;
    if (s.kind == OBSERVE && h->mode == RV_HOOK_MODE_REPLACE)
        goto done;
    struct chain *c = rvx_chains[slot];
    if (!c) {
        u32 bytes = sizeof *c + (replayed(s.kind) ? 4 * sizeof(u32) : 0);
        if (chain_left < bytes) {
            cfw_rvx_unlock(irq);
            if (grow_chains())
                goto retry;
            return NO_MEMORY;
        }
        c = rvx_chains[slot] = (struct chain *)chain_room;
        chain_room += bytes;
        chain_left -= bytes;
    }
    struct binding **insert = &c->head;
    for (struct binding *b = c->head; b; b = b->next) {
        if (b->pkg == p && b->fn == h->value) {
            result = ALREADY_BOUND;
            goto done;
        }
        if (!s.chain || h->mode == RV_HOOK_MODE_REPLACE ||
            b->mode == RV_HOOK_MODE_REPLACE) {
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
    unsigned pages;
    struct binding *b = free_binding(&pages);
    if (!b) {
        cfw_rvx_unlock(irq);
        if (pages < MOST_PAGES && grow_bindings())
            goto retry;
        return NO_MEMORY;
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
        write_far(s.address, 0xe51ff004, patched(c, slot, h->value));
    else if (first)
        cfw_rvx_write(s.address, patched(c, slot, h->value));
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

static void remove_binding(unsigned slot, struct binding **it)
{
    struct chain *c = rvx_chains[slot];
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
    u32 ours = patched(c, slot, b->fn);
    if (c->far && w[0] == 0xe51ff004 && w[1] == ours)
        write_far(c->address, c->previous, c->replay[1]);
    else if (!c->far && w[0] == ours)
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
            remove_binding(slot, it);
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
            remove_binding(slot, it);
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
                remove_binding(i, it);
            else
                it = &b->next;
        }
    }
    cfw_rvx_unlock(irq);
}

/* Ends a walk of `c` that began under the lock with `c->walkers` raised.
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
void rvx_leave_chain(struct chain *c)
{
    u32 irq = cfw_rvx_lock();
    if (!--c->walkers && c->retired) {
        c->retired = 0;
        for (struct binding_page *page = binding_pages; page; page = page->next)
            for (unsigned i = 0; i < PAGE_BINDINGS; i++)
                if (page->bindings[i].retired && page->bindings[i].left == c)
                    page->bindings[i].retired = 0;
    }
    cfw_rvx_unlock(irq);
}

/* Apple's callee is in the word the site had, which the first bind keeps. */
u32 rvx_site_call(u32 id, u32 a, u32 b, u32 c)
{
    struct site s;
    u32 irq = cfw_rvx_lock();
    int slot = locate(NULL, id, &s);
    struct chain *chain = slot < 0 ? NULL : rvx_chains[slot];
    u32 word = 0;
    if (slot >= 0 && s.kind == CALL && s.argc <= 3)
        word = chain && chain->head ? chain->previous : *(volatile u32 *)s.address;
    if (word >> 24 != 0xeb) {
        cfw_rvx_unlock(irq);
        return 0;
    }
    if (chain)
        chain->walkers++;
    struct continuation ctx = {chain ? chain->head : NULL, 0,
                               s.address + 8 + ((int32_t)(word << 8) >> 6), s.argc & 15, 0};
    cfw_rvx_unlock(irq);
    u32 result = rvx_next(&ctx, a, b, c, 0, 0, 0);
    if (chain)
        rvx_leave_chain(chain);
    return result;
}

int rvx_site_argc(u32 id)
{
    int row = row_of(id, NAMED);
    if (row < 0)
        return -1;
    u32 kind = places[row].kind;
    return kind == WORD || kind == INSERT || kind == JUMP || kind == OBSERVE ||
                   kind == ENTRY_NORETURN
               ? -1
               : callings[places[row].calling].argc;
}
