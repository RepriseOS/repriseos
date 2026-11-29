/* SPDX-License-Identifier: GPL-3.0-only */

/*
 * The small C runtime the decoders need: memory and string primitives and a
 * heap on top of the firmware's operator new/delete.
 */

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "native/bindings.h"
#include "pcm.h"
#include "trace.h"

/* Rockbox codec glue references this; nothing here calls through it. */
struct codec_api;
struct codec_api *ci;

/* Keep GCC from turning these loops back into calls to themselves. */
#define PRIMITIVE __attribute__((optimize("no-tree-loop-distribute-patterns")))

typedef void *(*new_fn)(uint32_t);
typedef void (*delete_fn)(void *);

PRIMITIVE void *memcpy(void *dst, const void *src, size_t n)
{
    uint8_t *d = dst;
    const uint8_t *s = src;
    if ((((uintptr_t)d | (uintptr_t)s) & 3) == 0) {
        for (; n >= 16; n -= 16, d += 16, s += 16) {
            ((uint32_t *)d)[0] = ((const uint32_t *)s)[0];
            ((uint32_t *)d)[1] = ((const uint32_t *)s)[1];
            ((uint32_t *)d)[2] = ((const uint32_t *)s)[2];
            ((uint32_t *)d)[3] = ((const uint32_t *)s)[3];
        }
        for (; n >= 4; n -= 4, d += 4, s += 4)
            *(uint32_t *)d = *(const uint32_t *)s;
    }
    while (n--)
        *d++ = *s++;
    return dst;
}

PRIMITIVE void *memmove(void *dst, const void *src, size_t n)
{
    uint8_t *d = dst;
    const uint8_t *s = src;
    if (d <= s || d >= s + n)
        return memcpy(dst, src, n);
    while (n--)
        d[n] = s[n];
    return dst;
}

PRIMITIVE void *memset(void *dst, int c, size_t n)
{
    uint8_t *d = dst;
    uint32_t word = (uint8_t)c * 0x01010101u;
    while (n && ((uintptr_t)d & 3)) {
        *d++ = (uint8_t)c;
        n--;
    }
    for (; n >= 4; n -= 4, d += 4)
        *(uint32_t *)d = word;
    while (n--)
        *d++ = (uint8_t)c;
    return dst;
}

int memcmp(const void *a, const void *b, size_t n)
{
    const uint8_t *x = a, *y = b;
    for (; n; n--, x++, y++)
        if (*x != *y)
            return *x - *y;
    return 0;
}

void *memchr(const void *s, int c, size_t n)
{
    const uint8_t *p = s;
    for (; n; n--, p++)
        if (*p == (uint8_t)c)
            return (void *)p;
    return NULL;
}

size_t strlen(const char *s)
{
    size_t n = 0;
    while (s[n])
        n++;
    return n;
}

/* Each block is prefixed with its size so realloc can copy it. */
#define BLOCK_HEADER 8

void *codec_malloc(size_t size)
{
    pump_io_enter(); /* the heap lock: not held from below the UI */
    uint8_t *block = ((new_fn)OSOS_OPERATOR_NEW)((uint32_t)size + BLOCK_HEADER);
    pump_io_leave();
    if (!block) {
        trace("malloc %u failed", (uint32_t)size);
        return NULL;
    }
    *(size_t *)block = size;
    return block + BLOCK_HEADER;
}

void codec_free(void *ptr)
{
    if (!ptr)
        return;
    pump_io_enter();
    ((delete_fn)OSOS_OPERATOR_DELETE)((uint8_t *)ptr - BLOCK_HEADER);
    pump_io_leave();
}

void *codec_calloc(size_t count, size_t size)
{
    size_t bytes = count * size;
    if (size && bytes / size != count)
        return NULL;
    void *ptr = codec_malloc(bytes);
    if (ptr)
        memset(ptr, 0, bytes);
    return ptr;
}

void *codec_realloc(void *ptr, size_t size)
{
    if (!ptr)
        return codec_malloc(size);
    size_t old = *(size_t *)((uint8_t *)ptr - BLOCK_HEADER);
    if (size <= old)
        return ptr;
    void *grown = codec_malloc(size);
    if (grown) {
        memcpy(grown, ptr, old);
        codec_free(ptr);
    }
    return grown;
}

/* Heapsort: Tremor sorts small tables while setting up a stream. */
static void swap_bytes(uint8_t *a, uint8_t *b, size_t n)
{
    while (n--) {
        uint8_t t = *a;
        *a++ = *b;
        *b++ = t;
    }
}

static void sift(uint8_t *base, size_t root, size_t count, size_t size,
                 int (*compare)(const void *, const void *))
{
    for (;;) {
        size_t child = 2 * root + 1;
        if (child >= count)
            return;
        if (child + 1 < count && compare(base + child * size, base + (child + 1) * size) < 0)
            child++;
        if (compare(base + root * size, base + child * size) >= 0)
            return;
        swap_bytes(base + root * size, base + child * size, size);
        root = child;
    }
}

void qsort(void *base, size_t count, size_t size, int (*compare)(const void *, const void *))
{
    uint8_t *b = base;
    for (size_t i = count / 2; i-- > 0;)
        sift(b, i, count, size, compare);
    for (size_t end = count; end-- > 1;) {
        swap_bytes(b, b + end * size, size);
        sift(b, 0, end, size, compare);
    }
}
