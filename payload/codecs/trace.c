/* SPDX-License-Identifier: GPL-3.0-only */

#include "trace.h"

#if CODEC_TRACE
#include <stdarg.h>

#include "osos.h"

#define TRACE_BYTES 0x6000
#define TRACE_FILE "/RepriseCodec.log"

/* A ring: the newest TRACE_BYTES of text. Written to the file only on
 * request (trace_dump), never during playback, since a file write while the
 * disk switches to USB mode can crash. */
static char text[TRACE_BYTES];
static uint32_t head; /* total bytes ever written */

static void put(char c)
{
    text[head++ % TRACE_BYTES] = c;
}

static void number(uint32_t value, unsigned base, int negative, unsigned width)
{
    char digits[12];
    unsigned n = 0;
    do {
        unsigned d = value % base;
        digits[n++] = (char)(d < 10 ? '0' + d : 'a' + d - 10);
        value /= base;
    } while (value);
    if (negative)
        digits[n++] = '-';
    while (width > n) {
        put(' ');
        width--;
    }
    while (n)
        put(digits[--n]);
}

void trace(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    number(trace_now() / 1000, 10, 0, 8); /* milliseconds */
    put(' ');
    for (const char *f = format; *f; f++) {
        if (*f != '%') {
            put(*f);
            continue;
        }
        unsigned width = 0;
        while (f[1] >= '0' && f[1] <= '9')
            width = width * 10 + (unsigned)(*++f - '0');
        switch (*++f) {
        case 's': {
            const char *s = va_arg(args, const char *);
            for (; s && *s; s++)
                put(*s);
            break;
        }
        case 'u':
            number(va_arg(args, uint32_t), 10, 0, width);
            break;
        case 'd': {
            int32_t v = va_arg(args, int32_t);
            number(v < 0 ? (uint32_t)-v : (uint32_t)v, 10, v < 0, width);
            break;
        }
        case 'x':
            number(va_arg(args, uint32_t), 16, 0, width);
            break;
        default:
            put(*f);
            break;
        }
    }
    put('\n');
    va_end(args);
}

void trace_flush(void)
{
}

/* IRAM use map for finding room for decoder code: one character per KiB of
 * the 256 KiB at 0x22000000, '.' all zero, 'x' not, upper case if the block
 * changed since the previous dump (a 16-bit sum per block). */
#define IRAM_BASE 0x22000000u
#define IRAM_BLOCKS 256u
static uint16_t iram_sums[IRAM_BLOCKS];

static void iram_map(void *handle)
{
    uint32_t written;
    char line[66];
    for (uint32_t row = 0; row < IRAM_BLOCKS / 64; row++) {
        for (uint32_t i = 0; i < 64; i++) {
            uint32_t block = row * 64 + i, any = 0, sum = 0;
            const volatile uint32_t *w = (const volatile uint32_t *)(IRAM_BASE + block * 1024);
            for (uint32_t k = 0; k < 256; k++) {
                any |= w[k];
                sum = sum * 31 + w[k];
            }
            uint16_t folded = (uint16_t)(sum ^ (sum >> 16));
            int changed = folded != iram_sums[block];
            iram_sums[block] = folded;
            line[i] = any ? (changed ? 'X' : 'x') : (changed ? 'O' : '.');
        }
        line[64] = '\n';
        osos_file_write(handle, line, 65, &written);
    }
}

#if !defined(CODEC_HOST_TEST)
/* Apple's shared block cache and its clients, for sizing it on flash: each
 * client's vtable (to tell who it is), weight (0: keeps its blocks), desired
 * bytes and blocks held. Client ring nodes are {next, previous, client **}. */
static void cache_map(void)
{
    uint8_t *cache = *(uint8_t **)0x089d380c;
    if (!cache)
        return;
    ((int (*)(void *))0x08258b34)(cache + 0x148);
    const uint32_t *heap = *(uint32_t *const *)0x089d2c78; /* MainHeap */
    trace("cache block %u total %u free %u pending %u heap %u",
          *(uint32_t *)(cache + 0x30), *(uint32_t *)(cache + 0x34),
          *(uint32_t *)(cache + 0x14), *(uint32_t *)(cache + 0x1c0),
          heap ? heap[0] : 0);
    void **ring = (void **)(cache + 0x28);
    unsigned n = 0;
    for (void **node = ring[0]; node && node != ring && n < 40; node = node[0], n++) {
        uint8_t *client = node[2] ? *(uint8_t **)node[2] : 0;
        if (!client)
            continue;
        trace("client %x vt %x weight %u flags %x desired %u held %u assigned %u",
              (uint32_t)client, *(uint32_t *)client, *(uint32_t *)(client + 0x40),
              *(uint32_t *)(client + 0x44), *(uint32_t *)(client + 0x48),
              *(uint32_t *)(client + 0x18), *(uint32_t *)(client + 0x1c));
    }
    ((int (*)(void *))0x08258b38)(cache + 0x148);
}
#else
static void cache_map(void)
{
}
#endif

void trace_dump(void)
{
    cache_map();
    if (!head)
        return;
    struct osos_path path;
    void *handle;
    osos_path_init(&path, TRACE_FILE);
    if (osos_file_open(&path, 2, &handle))
        return;
    uint32_t size = 0, written = 0, end = head;
    osos_file_size(handle, &size);
    osos_file_seek(handle, size, 0);
    static const char mark[] = "---- dump\n";
    osos_file_write(handle, mark, sizeof mark - 1, &written);
    if (end > TRACE_BYTES) { /* oldest part first */
        uint32_t at = end % TRACE_BYTES;
        osos_file_write(handle, text + at, TRACE_BYTES - at, &written);
        osos_file_write(handle, text, at, &written);
    } else {
        osos_file_write(handle, text, end, &written);
    }
    static const char iram[] = "---- iram\n";
    osos_file_write(handle, iram, sizeof iram - 1, &written);
    iram_map(handle);
    osos_file_close(handle);
}
#endif
