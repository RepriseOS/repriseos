/* SPDX-License-Identifier: GPL-3.0-only */

/*
 * Picks a decoder by extension and runs every decoder call on a private
 * stack: the decoders keep large arrays on the stack, and the firmware's
 * audio threads were sized for its own decoders.
 */

#include <string.h>

#include "osos.h"
#include "pcm.h"
#include "trace.h"

#define STACK_BYTES 0x4000 /* measured: Opus 7 KB, FLAC/WAV 1 KB */
#define STACK_FILL 0x5a5a5a5au

typedef void *(*new_fn)(uint32_t);
typedef void (*delete_fn)(void *);

int codec_call_on_stack(int (*fn)(void *), void *arg, void *stack_top);

struct pcm_stream {
    struct pcm_source *source;
    void *file;
    uint8_t *stack;
};

enum format { NONE, OPUS, FLAC, WAV, VORBIS };

static int extension_is(const char *path, unsigned n, const char *ext)
{
    unsigned e = 0;
    while (ext[e])
        e++;
    if (n < e + 1 || path[n - e - 1] != '.')
        return 0;
    for (unsigned i = 0; i < e; i++) {
        char c = path[n - e + i];
        if ((char)(c >= 'A' && c <= 'Z' ? c + 32 : c) != ext[i])
            return 0;
    }
    return 1;
}

static enum format format_of(const char *path)
{
    unsigned n = 0;
    while (path[n])
        n++;
    /* "opu"/"fla": 8.3 aliases, used for paths that only fit that way */
    return extension_is(path, n, "opus") || extension_is(path, n, "opu")   ? OPUS
           : extension_is(path, n, "flac") || extension_is(path, n, "fla") ? FLAC
           : extension_is(path, n, "wav")  ? WAV
           : extension_is(path, n, "ogg") || extension_is(path, n, "oga") ? VORBIS
                                           : NONE;
}

/* ---------------------------------------------------------------- file access
 * Decoders read through a block cache that only ever asks the filesystem for
 * whole, 4 KB-aligned blocks at 4 KB-aligned offsets. Unaligned reads were
 * measured coming back with the wrong last ~240 bytes now and then (the part
 * past a 4 KB boundary, while Apple's player read another file at the same
 * time), which cost Opus a whole Ogg page, i.e. a jump of about a second. */
#define FILE_BLOCK 4096u
#define FILE_CACHE (8 * FILE_BLOCK)

struct codec_file {
    void *handle;
    uint32_t size, pos;
    uint32_t start, len;   /* cached bytes [start, start + len) */
    uint8_t *raw, *cache;  /* allocation; cache = raw aligned to 32 bytes */
};

static void close_file(struct codec_file *f)
{
    if (!f)
        return;
    pump_io_enter();
    if (f->handle)
        osos_file_close(f->handle);
    if (f->raw)
        ((delete_fn)OSOS_OPERATOR_DELETE)(f->raw);
    ((delete_fn)OSOS_OPERATOR_DELETE)(f);
    pump_io_leave();
}

static int open_file_raised(const char *path, void **file);

static int open_file(const char *path, void **file)
{
    pump_io_enter();
    int result = open_file_raised(path, file);
    pump_io_leave();
    return result;
}

static int open_file_raised(const char *path, void **file)
{
    struct osos_path p;
    struct codec_file *f = ((new_fn)OSOS_OPERATOR_NEW)(sizeof *f);
    *file = 0;
    if (!f)
        return -1;
    f->handle = 0;
    f->raw = ((new_fn)OSOS_OPERATOR_NEW)(FILE_CACHE + 32);
    f->cache = f->raw ? (uint8_t *)(((uintptr_t)f->raw + 31) & ~(uintptr_t)31) : 0;
    f->size = f->pos = f->start = f->len = 0;
    osos_path_init(&p, path);
    if (!f->raw || osos_file_open(&p, 1, &f->handle)) {
        f->handle = 0;
        close_file(f);
        return -1;
    }
    osos_file_size(f->handle, &f->size);
    *file = f;
    return 0;
}

int codec_file_read(void *file, void *data, uint32_t bytes)
{
    struct codec_file *f = file;
    uint8_t *out = data;
    uint32_t done = 0;
    while (done < bytes && f->pos < f->size) {
        if (f->pos < f->start || f->pos >= f->start + f->len) {
            uint32_t start = f->pos & ~(FILE_BLOCK - 1), got = 0;
            f->len = 0;
            pump_io_enter();
            int failed = osos_file_seek(f->handle, start, 0);
            if (!failed)
                osos_file_read(f->handle, f->cache, FILE_CACHE, &got);
            pump_io_leave();
            if (failed)
                break;
            if (got <= f->pos - start)
                break;
            f->start = start;
            f->len = got;
        }
        uint32_t at = f->pos - f->start, n = f->len - at;
        if (n > bytes - done)
            n = bytes - done;
        memcpy(out + done, f->cache + at, n);
        done += n;
        f->pos += n;
    }
    return done ? (int)done : (f->pos >= f->size ? 0 : -1);
}

int codec_file_seek(void *file, uint32_t offset)
{
    struct codec_file *f = file;
    if (offset > f->size)
        return -1;
    f->pos = offset;
    return 0;
}

uint32_t codec_file_size(void *file)
{
    return ((struct codec_file *)file)->size;
}

/* WAVs go to the native reader unless their header says it would refuse them. */
static int wav_wants_decoder(const char *path)
{
    void *file;
    if (open_file(path, &file))
        return 0;
    int wants = wav_needs_decoder(file);
    close_file(file);
    return wants;
}

int pcm_handles(const char *path)
{
    if (!path)
        return 0;
    enum format format = format_of(path);
    return format == WAV ? wav_wants_decoder(path) : format != NONE;
}

/* ---------------------------------------------------------------- calls */
struct call {
    struct pcm_stream *stream;
    enum format format;
    int16_t *out;
    uint32_t value;
};

static int on_stack(struct pcm_stream *stream, int (*fn)(void *), struct call *call)
{
    call->stream = stream;
    return codec_call_on_stack(fn, call, stream->stack + STACK_BYTES);
}

static int open_call(void *arg)
{
    struct call *c = arg;
    void *file = c->stream->file;
    if (c->format == OPUS)
        c->stream->source = opus_source_open(file);
    else if (c->format == FLAC)
        c->stream->source = pcm_from_blocks(flac_source_open(file));
    else if (c->format == WAV)
        c->stream->source = pcm_from_blocks(wav_source_open(file));
    else if (c->format == VORBIS)
        c->stream->source = pcm_from_blocks(vorbis_source_open(file));
    return c->stream->source ? 0 : -1;
}

static int read_call(void *arg)
{
    struct call *c = arg;
    struct pcm_source *s = c->stream->source;
    return s->ops->read(s, c->out, c->value);
}

static int seek_call(void *arg)
{
    struct call *c = arg;
    struct pcm_source *s = c->stream->source;
    return s->ops->seek(s, c->value);
}

static int close_call(void *arg)
{
    struct call *c = arg;
    struct pcm_source *s = c->stream->source;
    s->ops->close(s);
    return 0;
}

struct pcm_stream *pcm_open(const char *path, struct pcm_info *info)
{
    enum format format = path ? format_of(path) : NONE;
    if (format == NONE)
        return 0;
    struct pcm_stream *stream = ((new_fn)OSOS_OPERATOR_NEW)(sizeof *stream);
    if (!stream)
        return 0;
    stream->source = 0;
    stream->file = 0;
    stream->stack = ((new_fn)OSOS_OPERATOR_NEW)(STACK_BYTES);
    uint32_t start = trace_now();
    unsigned tail = 0;
    while (path[tail])
        tail++;
    const char *name = path + (tail > 48 ? tail - 48 : 0);
    if (stream->stack) {
        for (uint32_t i = 0; i < STACK_BYTES / 4; i++)
            ((uint32_t *)stream->stack)[i] = STACK_FILL;
    }
    if (stream->stack && !open_file(path, &stream->file)) {
        struct call call = {.format = format};
        if (on_stack(stream, open_call, &call) == 0) {
            *info = stream->source->info;
            trace("open %s: %u Hz %u ch %u frames, %u us", name, info->rate, info->channels,
                  info->frames, trace_now() - start);
            return stream;
        }
        trace("open %s: decoder refused the file", name);
    } else {
        trace("open %s: %s", name, stream->stack ? "file open failed" : "no memory for stack");
        stream->file = 0;
    }
    pcm_close(stream);
    trace_flush();
    return 0;
}

int pcm_read(struct pcm_stream *stream, int16_t *out, uint32_t frames)
{
    struct call call = {.out = out, .value = frames};
    return on_stack(stream, read_call, &call);
}

int pcm_seek(struct pcm_stream *stream, uint32_t frame)
{
    struct call call = {.value = frame};
    return on_stack(stream, seek_call, &call);
}

void pcm_close(struct pcm_stream *stream)
{
    if (!stream)
        return;
    if (stream->source) {
        struct call call = {0};
        on_stack(stream, close_call, &call);
    }
    if (stream->file)
        close_file(stream->file);
    if (stream->stack) {
        uint32_t untouched = 0;
        while (untouched < STACK_BYTES / 4 && ((uint32_t *)stream->stack)[untouched] == STACK_FILL)
            untouched++;
        trace("close: stack used %u of %u bytes", STACK_BYTES - untouched * 4, STACK_BYTES);
        ((delete_fn)OSOS_OPERATOR_DELETE)(stream->stack);
    }
    ((delete_fn)OSOS_OPERATOR_DELETE)(stream);
    trace_flush();
}
