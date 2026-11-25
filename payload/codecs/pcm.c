/* SPDX-License-Identifier: GPL-3.0-only */

/*
 * Picks a decoder by extension and runs every decoder call on a private
 * stack: the decoders keep large arrays on the stack, and the firmware's
 * audio threads were sized for its own decoders.
 */

#include "osos.h"
#include "pcm.h"

#define STACK_BYTES 0x8000

typedef void *(*new_fn)(uint32_t);
typedef void (*delete_fn)(void *);

int codec_call_on_stack(int (*fn)(void *), void *arg, void *stack_top);

struct pcm_stream {
    struct pcm_source *source;
    void *file;
    uint8_t *stack;
};

enum format { NONE, OPUS };

static enum format format_of(const char *path)
{
    unsigned n = 0;
    while (path[n])
        n++;
    if (n < 5 || path[n - 5] != '.')
        return NONE;
    char e[4];
    for (int i = 0; i < 4; i++) {
        char c = path[n - 4 + i];
        e[i] = (char)(c >= 'A' && c <= 'Z' ? c + 32 : c);
    }
    if (e[0] == 'o' && e[1] == 'p' && e[2] == 'u' && e[3] == 's')
        return OPUS;
    return NONE;
}

int pcm_handles(const char *path)
{
    return path && format_of(path) != NONE;
}

/* ---------------------------------------------------------------- file access */
int codec_file_read(void *file, void *data, uint32_t bytes)
{
    uint32_t got = 0;
    if (osos_file_read(file, data, bytes, &got))
        return got ? (int)got : -1;
    return (int)got;
}

int codec_file_seek(void *file, uint32_t offset)
{
    return osos_file_seek(file, offset, 0) ? -1 : 0;
}

uint32_t codec_file_size(void *file)
{
    uint32_t size = 0;
    return osos_file_size(file, &size) ? 0 : size;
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
    if (c->format == OPUS)
        c->stream->source = opus_source_open(c->stream->file);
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
    struct osos_path p;
    osos_path_init(&p, path);
    if (stream->stack && !osos_file_open(&p, 1, &stream->file)) {
        struct call call = {.format = format};
        if (on_stack(stream, open_call, &call) == 0) {
            *info = stream->source->info;
            return stream;
        }
    } else {
        stream->file = 0;
    }
    pcm_close(stream);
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
        osos_file_close(stream->file);
    if (stream->stack)
        ((delete_fn)OSOS_OPERATOR_DELETE)(stream->stack);
    ((delete_fn)OSOS_OPERATOR_DELETE)(stream);
}
