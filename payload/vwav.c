/* SPDX-License-Identifier: GPL-3.0-only */

/*
 * Virtual WAV files: play formats the native firmware cannot decode.
 *
 * The reader factory picks a reader by file extension. For extensions handled
 * here it builds a native WAV reader whose file object is ours: it serves a
 * RIFF/WAVE header followed by 16-bit PCM produced on the fly, so the native
 * WAV code does duration, seeking, buffering and output.
 *
 * The PCM comes from the decoders in codecs/.
 */

#include "osos.h"
#include "patch.h"
#include "codecs/pcm.h"
#include "codecs/trace.h"

typedef void *(*new_fn)(uint32_t);
typedef void (*delete_fn)(void *);
typedef void *(*ctor_fn)(void *);
typedef int (*parse_fn)(void *);
typedef void *(*strncpy_fn)(void *, const void *, uint32_t);
typedef int (*method_fn)(void *);

int cfw_reader_factory_original(void *a0, const char *path, void **out, uint32_t a3);

#define WAV_HEADER_BYTES 44
#define READER_VTABLE_WORDS 19
#define READER_OPEN_SLOT 2
#define READER_CLOSE_SLOT 9
#define READER_FILE 4     /* reader word holding its file object */
#define READER_PATH 5     /* reader words holding a 0x400-byte path copy */

/* ---------------------------------------------------------------- file object */
#define BUFFER_FRAMES 2048

void *memcpy(void *dst, const void *src, size_t n);
/* Apple's player dereferences the reader the factory returns without checking,
 * so the factory must not fail. Keep a block in reserve to release when the
 * heap is momentarily exhausted (seen when skipping tracks rapidly). */
#define RESERVE_BYTES 0x10000
static void *reserve;

struct vfile {
    const void *const *vt;
    char path[260];
    struct pcm_stream *pcm;
    struct pump *pump;     /* decode-ahead worker, when available */
    struct pcm_info info;
    uint32_t pos;          /* byte position in the virtual WAV file */
    int16_t *buffer;       /* decoded frames [buffer_frame, buffer_frame + buffer_count) */
    uint32_t buffer_frame, buffer_count;
    uint32_t next_frame;   /* frame the decoder produces next */
};

PATCH_ARM static void *vfile_delete(struct vfile *f);

static uint32_t frame_bytes(const struct vfile *f)
{
    return f->info.channels * 2;
}

static uint32_t data_bytes(const struct vfile *f)
{
    return f->info.frames * frame_bytes(f);
}

PATCH_ARM static int vfile_close(struct vfile *f)
{
    if (pump_detach(f->pump))
        pcm_close(f->pcm);
    f->pump = 0;
    f->pcm = 0;
    if (f->buffer)
        ((delete_fn)OSOS_OPERATOR_DELETE)(f->buffer);
    f->buffer = 0;
    return 0;
}

PATCH_ARM static int vfile_open(struct vfile *f)
{
    vfile_close(f);
    f->pcm = pcm_open(f->path, &f->info);
    if (!f->pcm)
        return 3;
    f->buffer = ((new_fn)OSOS_OPERATOR_NEW)(BUFFER_FRAMES * frame_bytes(f));
    if (!f->buffer) {
        vfile_close(f);
        return 3;
    }
    f->pos = 0;
    f->buffer_frame = f->buffer_count = f->next_frame = 0;
    f->pump = pump_attach(f->pcm, f->info.channels, f->info.frames, f->info.rate);
    return 0;
}

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static void header(const struct vfile *f, uint8_t *h)
{
    static const char tags[] = "RIFF....WAVEfmt ";
    for (int i = 0; i < 16; i++)
        h[i] = (uint8_t)tags[i];
    put32(h + 4, WAV_HEADER_BYTES - 8 + data_bytes(f));
    put32(h + 16, 16);
    h[20] = 1, h[21] = 0;                       /* PCM */
    h[22] = (uint8_t)f->info.channels, h[23] = 0;
    put32(h + 24, f->info.rate);
    put32(h + 28, f->info.rate * frame_bytes(f));
    h[32] = (uint8_t)frame_bytes(f), h[33] = 0;
    h[34] = 16, h[35] = 0;
    h[36] = 'd', h[37] = 'a', h[38] = 't', h[39] = 'a';
    put32(h + 40, data_bytes(f));
}

/* Make `frame` buffered, decoding (and seeking first if needed). */
static void fill(struct vfile *f, uint32_t frame)
{
    int n;
    if (f->pump) {
        n = (int)pump_read(f->pump, frame, f->buffer, BUFFER_FRAMES);
    } else {
        if (frame != f->next_frame) {
            trace("decoder seek %u -> %u", f->next_frame, frame);
            pcm_seek(f->pcm, frame);
            f->next_frame = frame;
        }
        n = pcm_read(f->pcm, f->buffer, BUFFER_FRAMES);
    }
    uint32_t left = f->info.frames - frame;
    if (n <= 0) {
        /* Damaged or short file: pad with silence up to the declared length. */
        n = (int)(left < BUFFER_FRAMES ? left : BUFFER_FRAMES);
        for (uint32_t i = 0; i < (uint32_t)n * f->info.channels; i++)
            f->buffer[i] = 0;
    }
    f->buffer_frame = frame;
    f->buffer_count = (uint32_t)n;
    f->next_frame = frame + (uint32_t)n;
}

PATCH_ARM static int vfile_read(struct vfile *f, uint8_t *buf, int len, int mode)
{
    (void)mode; /* the WAV reader always reads raw bytes */
    uint32_t total = WAV_HEADER_BYTES + data_bytes(f), fb = frame_bytes(f);
    int done = 0;
    uint32_t started = trace_now();
    while (done < len && f->pos < total) {
        if (f->pos < WAV_HEADER_BYTES) {
            uint8_t h[WAV_HEADER_BYTES];
            header(f, h);
            buf[done++] = h[f->pos++];
            continue;
        }
        uint32_t off = f->pos - WAV_HEADER_BYTES, frame = off / fb;
        if (frame < f->buffer_frame || frame >= f->buffer_frame + f->buffer_count)
            fill(f, frame);
        uint32_t at = off - f->buffer_frame * fb;
        uint32_t n = f->buffer_count * fb - at;
        if (n > (uint32_t)(len - done))
            n = (uint32_t)(len - done);
        memcpy(buf + done, (uint8_t *)f->buffer + at, n);
        done += (int)n;
        f->pos += n;
    }
    uint32_t ms = (trace_now() - started) / 1000;
    if (ms >= 50)
        trace("read @%u len %d: %u ms", f->pos - (uint32_t)done, len, ms);
    return done;
}

/* Seek(this, padding, 64-bit offset in r2:r3, whence on the stack). */
PATCH_ARM static int vfile_seek(struct vfile *f, uint32_t pad, uint64_t off, int whence)
{
    (void)pad;
    uint64_t base = whence == 1 ? f->pos : whence == 2 ? WAV_HEADER_BYTES + data_bytes(f) : 0;
    uint64_t to = base + off;
    if (to > WAV_HEADER_BYTES + data_bytes(f))
        return 3;
    if ((uint32_t)to != f->pos)
        trace("file seek %u -> %u", f->pos, (uint32_t)to);
    f->pos = (uint32_t)to;
    return 0;
}

PATCH_ARM static uint32_t vfile_size(struct vfile *f)
{
    return WAV_HEADER_BYTES + data_bytes(f);
}

PATCH_ARM static uint32_t vfile_tell(struct vfile *f)
{
    return f->pos;
}

PATCH_ARM static int vfile_flush(struct vfile *f)
{
    (void)f;
    return 0;
}

PATCH_ARM static void *vfile_dtor(struct vfile *f)
{
    vfile_close(f);
    return f;
}

static const void *const vfile_vtable[9] = {
    (const void *)vfile_dtor,  (const void *)vfile_delete, (const void *)vfile_open,
    (const void *)vfile_close, (const void *)vfile_read,   (const void *)vfile_seek,
    (const void *)vfile_size,  (const void *)vfile_tell,   (const void *)vfile_flush,
};

PATCH_ARM static void *vfile_delete(struct vfile *f)
{
    vfile_close(f);
    ((delete_fn)OSOS_OPERATOR_DELETE)(f);
    return f;
}

static struct vfile *vfile_new(const char *path)
{
    struct vfile *f = ((new_fn)OSOS_OPERATOR_NEW)(sizeof *f);
    if (!f)
        return 0;
    f->vt = vfile_vtable;
    unsigned i = 0;
    for (; i < sizeof f->path - 1 && path[i]; i++)
        f->path[i] = path[i];
    f->path[i] = 0;
    f->pcm = 0;
    f->pump = 0;
    f->buffer = 0;
    f->pos = 0;
    return f;
}

/* ---------------------------------------------------------------- reader */
static uint32_t reader_vtable[READER_VTABLE_WORDS];

static void method(void *object, unsigned slot)
{
    ((method_fn)(*(void *const **)object)[slot])(object);
}

/* Native WAV reader Open, with our file object instead of a BufferedFile. */
PATCH_ARM static int vwav_reader_open(uint32_t *reader, const char *path)
{
    trace("reader %x open", (uint32_t)reader);
    if (reader[READER_FILE])
        ((method_fn)(*(void *const **)reader[READER_FILE])[1])((void *)reader[READER_FILE]);
    reader[READER_FILE] = 0;
    struct vfile *f = vfile_new(path);
    reader[READER_FILE] = (uint32_t)f;
    if (f && vfile_open(f) == 0) {
        ((strncpy_fn)OSOS_STRNCPY)(reader + READER_PATH, path, 0x400);
        if (((parse_fn)OSOS_WAV_PARSE_HEADER)(reader) == 0)
            return 0;
    }
    method(reader, READER_CLOSE_SLOT);
    return 3;
}

/* Replaces the native reader factory (r0 unused here, r1 path, r2 out). */
PATCH_ARM int cfw_reader_factory(void *a0, const char *path, void **out, uint32_t a3)
{
    int ours = path && out && pcm_handles(path);
    if (path) {
        unsigned n = 0;
        while (path[n])
            n++;
        trace("factory %s (%u bytes): %s", path + (n > 60 ? n - 60 : 0), n,
              ours ? "decoder" : "native");
        trace_flush();
    }
    if (!ours) {
        int r = cfw_reader_factory_original(a0, path, out, a3);
        if (r) {
            trace("factory: native reader refused (%d)", r);
            trace_flush();
        }
        return r;
    }
    if (!reserve)
        reserve = ((new_fn)OSOS_OPERATOR_NEW)(RESERVE_BYTES);
    uint32_t *reader = ((new_fn)OSOS_OPERATOR_NEW)(OSOS_WAV_READER_BYTES);
    if (!reader && reserve) {
        ((delete_fn)OSOS_OPERATOR_DELETE)(reserve);
        reserve = 0;
        reader = ((new_fn)OSOS_OPERATOR_NEW)(OSOS_WAV_READER_BYTES);
        trace("factory: heap exhausted, released the reserve");
        trace_flush();
    }
    if (!reader) {
        trace("factory: no memory for a reader");
        trace_flush();
        return 1;
    }
    ((ctor_fn)OSOS_WAV_READER_CTOR)(reader);
    if (!reader_vtable[0]) {
        const uint32_t *native = (const uint32_t *)OSOS_WAV_READER_VTABLE;
        for (unsigned i = 0; i < READER_VTABLE_WORDS; i++)
            reader_vtable[i] = native[i];
        reader_vtable[READER_OPEN_SLOT] = (uint32_t)vwav_reader_open;
    }
    reader[0] = (uint32_t)reader_vtable;
    *out = reader;
    return 0;
}

/* Called by cfw_player_open_guard when Apple's player has no reader yet.
 * The factory runs on another thread and can still be finishing (ours takes
 * longer than Apple's, more so while the disk spins up or is busy); wait for
 * it, and fail the open (the player then skips the track) only if it never
 * comes. Returns the reader, or 0. */
#define PLAYER_READER_OFFSET 0x107c
#define PLAYER_READER_WAIT_MS 5000
typedef void (*sleep_fn)(uint32_t milliseconds);
PATCH_ARM uint32_t cfw_player_wait_reader(uint32_t player)
{
    volatile uint32_t *slot = (volatile uint32_t *)(player + PLAYER_READER_OFFSET);
    for (int ms = 0; ms < PLAYER_READER_WAIT_MS; ms++) {
        if (*slot) {
            trace("player %x: reader arrived after %d ms", player, ms);
            return *slot;
        }
        ((sleep_fn)0x082bd9b8)(1); /* GameSystem_Sleep */
    }
    trace("player %x: open with no reader (guarded)", player);
    trace_flush();
    return 0;
}
