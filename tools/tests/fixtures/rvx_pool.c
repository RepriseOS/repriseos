/* SPDX-License-Identifier: GPL-3.0-only */

/* Runs the fixed-pool replacement through random allocations and frees. After each
 * step the pool must hold the chunks Apple's functions would: every slot belongs to one
 * chunk, a chunk is only added when all are full and leaves with its last slot. */

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define _Static_assert(...)
#include "resident/patch.h"
#include "runtime/internal.h"
#include "osos-2.0.5.h"
#undef _Static_assert

/* The pool's layout with room for host pointers. */
#undef PATCH_ARM
#define PATCH_ARM
#undef NATIVE_CALL
#define NATIVE_CALL(name) test_##name
#undef FixedPool_slot_size
#define FixedPool_slot_size 8
#undef FixedPool_slots
#define FixedPool_slots 16
#undef FixedPool_chunks
#define FixedPool_chunks 24
#undef FixedPoolChunk_pool
#define FixedPoolChunk_pool 8
#undef FixedPoolChunk_next
#define FixedPoolChunk_next 16
#undef FixedPoolChunk_slots
#define FixedPoolChunk_slots 24
#undef FixedPoolChunk_free
#define FixedPoolChunk_free 32
#undef FixedPoolChunk_first
#define FixedPoolChunk_first 40
#undef FixedPoolChunk_last
#define FixedPoolChunk_last 48
#undef FixedPoolChunk_free_list
#define FixedPoolChunk_free_list 56
#undef FixedPoolChunk_bytes
#define FixedPoolChunk_bytes 64
#undef FixedPoolChunk_AllocationBytes
#define FixedPoolChunk_AllocationBytes 72

static int refuse, chunks_live;

static int test_FixedPool_IsValid(const void *pool)
{
    return pool && *(const uint32_t *)pool == FixedPool_Magic;
}

static void test_Memory_Zero(void *slot, int32_t bytes)
{
    memset(slot, 0, (size_t)bytes);
}

static void *test_Heap_Allocate(uint32_t bytes)
{
    if (refuse)
        return NULL;
    chunks_live++;
    return malloc(bytes);
}

static void test_FixedPool_FreeChunk(void *chunk);

/* The hooks hold their handlers in 32 bits, too few for a host address. */
struct test_hook {
    uintptr_t site, value;
    int priority, mode, reserved;
};

#define rvx_hook test_hook
#define u32 uintptr_t
#define rvx_bind_core(hook) ((void)(hook), OK)
#define rvx_next(next, ...) ((void)(next))
#define cfw_rvx_write(address, word) ((void)(address), (void)(word))
#include "../../../core/runtime/memory/pool.c"
#undef u32
#undef rvx_hook
#undef rvx_bind_core
#undef rvx_next
#undef cfw_rvx_write

uintptr_t rvx_pool_jumps[2][2];

static void test_FixedPool_FreeChunk(void *chunk)
{
    uint8_t *pool = CHUNK_FIELD(chunk, pool, uint8_t *);
    uint8_t **link = &RV_FIELD(pool, FixedPool_chunks, uint8_t *);
    while (*link != chunk)
        link = &CHUNK_FIELD(*link, next, uint8_t *);
    *link = CHUNK_FIELD(chunk, next, uint8_t *);
    chunks_live--;
    free(chunk);
}

u32 cfw_rvx_lock(void)
{
    return 0;
}

void cfw_rvx_unlock(u32 cpsr)
{
    (void)cpsr;
}

enum { POOLS = 12, SLOTS = 5, SIZE = 24, LIVE = 4000 };

static _Alignas(8) uint8_t pools[POOLS][32];
static uint8_t *live[POOLS][LIVE];
static int count[POOLS];

static void create(int p)
{
    memset(pools[p], 0, sizeof pools[p]);
    RV_FIELD(pools[p], 0, uint32_t) = FixedPool_Magic;
    RV_FIELD(pools[p], FixedPool_slot_size, uint32_t) = SIZE;
    RV_FIELD(pools[p], FixedPool_slots, uint32_t) = SLOTS;
}

static void destroy(int p)
{
    rvx_pool_forget(pools[p]);
    uint8_t *chunk;
    while ((chunk = RV_FIELD(pools[p], FixedPool_chunks, uint8_t *)))
        test_FixedPool_FreeChunk(chunk);
    count[p] = 0;
}

static int chunks(int p, int *free_slots)
{
    int n = 0;
    *free_slots = 0;
    for (uint8_t *c = RV_FIELD(pools[p], FixedPool_chunks, uint8_t *); c;
         c = CHUNK_FIELD(c, next, uint8_t *), n++) {
        uint32_t listed = 0;
        for (uint8_t *s = CHUNK_FIELD(c, free_list, uint8_t *); s; s = *(uint8_t **)s) {
            assert(chunk_holds(c, s));
            listed++;
        }
        /* An empty chunk stays only as the pool's one chunk. */
        assert(listed == CHUNK_FIELD(c, free, uint32_t));
        assert(listed < SLOTS || (!n && !CHUNK_FIELD(c, next, uint8_t *)));
        *free_slots += (int)listed;
    }
    return n;
}

static void allocate(int p)
{
    int free_before, free_after, before = chunks(p, &free_before);
    uint8_t *slot = pool_allocate(pools[p]);
    int after = chunks(p, &free_after);
    if (!slot) {
        assert(refuse && !free_before && after == before);
        return;
    }
    assert(after == before + !free_before);
    assert(free_after == (free_before ? free_before - 1 : SLOTS - 1));
    for (int i = 0; i < SIZE; i++)
        assert(!slot[i]);
    memset(slot, 0xa5, SIZE);
    live[p][count[p]++] = slot;
}

static void release(int p, int i)
{
    int free_before, free_after;
    chunks(p, &free_before);
    uint8_t *slot = live[p][i];
    for (int k = 0; k < SIZE; k++)
        assert(slot[k] == 0xa5);
    live[p][i] = live[p][--count[p]];
    pool_free(pools[p], slot);
    chunks(p, &free_after);
    assert(free_after == free_before + 1 || free_after == free_before - (SLOTS - 1));
}

int main(void)
{
    srand(1);
    for (int p = 0; p < POOLS; p++)
        create(p);
    assert(!pool_allocate(NULL));

    /* Long pools, more of them than hints, that grow and shrink in turns. */
    for (int round = 0; round < 24; round++) {
        int growing = round % 2 == 0;
        for (int step = 0; step < 6000; step++) {
            int p = rand() % POOLS;
            int grow = rand() % 10 < (growing ? 8 : 2);
            refuse = rand() % 50 == 0;
            if (grow && count[p] < LIVE)
                allocate(p);
            else if (count[p])
                release(p, rand() % 3 ? count[p] - 1 : rand() % count[p]);
        }
        /* A pool at the address of a destroyed one starts without its hint. */
        int p = rand() % POOLS;
        destroy(p);
        create(p);
    }

    /* A chunk that gets a slot back outside pool_free, as artwork.c does. */
    refuse = 0;
    destroy(0);
    create(0);
    for (int i = 0; i < 2000; i++) {
        uint8_t *slot = pool_allocate(pools[0]);
        if (i % 3) {
            live[0][count[0]++] = memset(slot, 0xa5, SIZE);
            continue;
        }
        uint8_t *chunk = RV_FIELD(pools[0], FixedPool_chunks, uint8_t *);
        while (!chunk_holds(chunk, slot))
            chunk = CHUNK_FIELD(chunk, next, uint8_t *);
        *(uint8_t **)slot = CHUNK_FIELD(chunk, free_list, uint8_t *);
        CHUNK_FIELD(chunk, free_list, uint8_t *) = slot;
        CHUNK_FIELD(chunk, free, uint32_t)++;
    }
    int unused;
    assert(chunks(0, &unused) == (count[0] + SLOTS) / SLOTS);

    /* A slot of another pool changes nothing. */
    int before = chunks(1, &unused);
    pool_free(pools[1], live[0][0]);
    assert(chunks(1, &unused) == before);

    for (int p = 0; p < POOLS; p++)
        destroy(p);
    assert(!chunks_live);
    puts("PASS: fixed pools");
    return 0;
}
