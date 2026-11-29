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
    /* +0x28 points at the ring's sentinel node (memory.c, 0x081808a8) */
    void **ring = *(void ***)(cache + 0x28);
    unsigned n = 0;
    for (void **node = ring ? ring[0] : 0; node && node != ring && n < 40;
         node = node[0], n++) {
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

#if !defined(CODEC_HOST_TEST)
/* Freeze dump: flip Hold three times within four seconds and a watch task
 * appends the trace ring, every RTXC task control block (52 bytes from
 * 0x08a2cbc8) with the memory each RAM pointer in it leads to (the saved
 * context frame among them: SPSR, r0-r12, lr, pc), and the kernel's IRAM
 * data to /RepriseFreeze.log. The watch task runs at priority 20, above the
 * UI and the players, so it still gets the CPU when they hang. Reads only;
 * nothing is locked except the file system for the write. */
#define FREEZE_FILE "/RepriseFreeze.log"
#define RTXC_TCBS 0x08a2cbc8u
#define RTXC_TCB_WORDS 13u
#define RTXC_TASKS 64u

static void *freeze_handle;

static void out(const char *text, uint32_t bytes)
{
    uint32_t written;
    osos_file_write(freeze_handle, text, bytes, &written);
}

static char *hex(char *at, uint32_t value)
{
    for (int shift = 28; shift >= 0; shift -= 4) {
        unsigned d = (value >> shift) & 15;
        *at++ = (char)(d < 10 ? '0' + d : 'a' + d - 10);
    }
    return at;
}

/* "addr: w w w w w w w w" lines */
static void words_out(uint32_t address, uint32_t count)
{
    char line[8 + 2 + 8 * 9 + 1];
    for (uint32_t i = 0; i < count; i += 8) {
        char *at = hex(line, address + i * 4);
        *at++ = ':';
        for (uint32_t k = i; k < i + 8 && k < count; k++) {
            *at++ = ' ';
            at = hex(at, ((const volatile uint32_t *)address)[k]);
        }
        *at++ = '\n';
        out(line, (uint32_t)(at - line));
    }
}

static int in_ram(uint32_t a)
{
    return !(a & 3) && ((a >= 0x08000000u && a < 0x0bfffc00u) ||
                        (a >= 0x22000000u && a < 0x2203fc00u));
}

static void freeze_dump(void)
{
    struct osos_path path;
    osos_path_init(&path, FREEZE_FILE);
    if (osos_file_open(&path, 2, &freeze_handle))
        return;
    uint32_t size = 0, written = 0, end = head;
    osos_file_size(freeze_handle, &size);
    osos_file_seek(freeze_handle, size, 0);
    static const char mark[] = "---- freeze\n";
    out(mark, sizeof mark - 1);
    if (end > TRACE_BYTES) {
        uint32_t at = end % TRACE_BYTES;
        osos_file_write(freeze_handle, text + at, TRACE_BYTES - at, &written);
        osos_file_write(freeze_handle, text, at, &written);
    } else {
        osos_file_write(freeze_handle, text, end, &written);
    }
    static const char tasks[] = "---- tasks (current tcb, then tcb words and where they point)\n";
    out(tasks, sizeof tasks - 1);
    words_out(0x2200adb4u, 1);
    for (uint32_t t = 0; t < RTXC_TASKS; t++) {
        uint32_t tcb = RTXC_TCBS + t * RTXC_TCB_WORDS * 4, any = 0;
        for (uint32_t k = 0; k < RTXC_TCB_WORDS; k++)
            any |= ((const uint32_t *)tcb)[k];
        if (!any)
            continue;
        static const char task[] = "-- task\n";
        out(task, sizeof task - 1);
        words_out(tcb, RTXC_TCB_WORDS);
        for (uint32_t k = 0; k < RTXC_TCB_WORDS; k++) {
            uint32_t w = ((const uint32_t *)tcb)[k];
            if (in_ram(w) && (w < RTXC_TCBS || w >= RTXC_TCBS + RTXC_TASKS * 52))
                words_out(w, 64);
        }
    }
    static const char kernel[] = "---- kernel data\n";
    out(kernel, sizeof kernel - 1);
    words_out(0x2200ad00u, 192);
    osos_file_close(freeze_handle);
}

typedef void *(*watch_create_fn)(const char *name, void (*entry)(void), const char *args,
                                 uint32_t priority_class, uint32_t stack, int a, int b);
#define WATCH_SLEEP(ms) ((void (*)(uint32_t))0x082bd9b8)(ms) /* GameSystem_Sleep */
#define WATCH_PRIORITY(p) ((void (*)(uint32_t, uint32_t))0x0802cff8)(0, p) /* KS_defpriority, self */
#define HOLD_LOCKED() ((int (*)(void))0x0807c010)() /* HoldSwitch_GetLogicalState */

static void watch(void)
{
    WATCH_PRIORITY(20);
    int last = HOLD_LOCKED();
    uint32_t flips[3] = {0, 0, 0}, count = 0;
    for (;;) {
        WATCH_SLEEP(100);
        int now = HOLD_LOCKED();
        if (now == last)
            continue;
        last = now;
        uint32_t ms = trace_now() / 1000;
        flips[0] = flips[1];
        flips[1] = flips[2];
        flips[2] = ms;
        if (++count >= 3 && flips[2] - flips[0] <= 4000) {
            trace("freeze dump");
            freeze_dump();
            count = 0;
        }
    }
}

void trace_watch_start(void)
{
    static int started;
    if (started)
        return;
    started = 1;
    ((watch_create_fn)0x080dee9c)("CodecWatchTask", watch, 0, 32, 0x1000, 0, 0);
}
#else
void trace_watch_start(void)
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
