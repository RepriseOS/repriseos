/* SPDX-License-Identifier: GPL-3.0-only */

/*
 * Decode ahead on a worker thread.
 *
 * Apple's StreamCacheReadTask reads our virtual WAV files in back-to-back
 * 64 KB requests, and the player waits on each one. Native reads mostly wait
 * on the disk; ours used to decode inside the call (20-200 ms). Here a single
 * worker thread keeps a ring of decoded PCM ahead of each open stream, so a
 * read is a copy whenever the audio is ready, and decoding fills the idle time
 * between Apple's read bursts.
 *
 * One producer (the worker) and one consumer (the stream's reader) per ring,
 * coordinated through volatile frame counters; this is a single-core CPU.
 */

#include "codeclib.h"
#include "pcm.h"
#include "trace.h"

#define MAX_STREAMS 4
#define RING_FRAMES 65536      /* ~1.4 s at 48 kHz */
#define BLOCK_FRAMES 2048      /* decoded per worker step */
#define WORKER_STACK 0x2000
#define WORKER_CLASS 32        /* native 49: level with the media player and artwork tasks,
                                * above window drawing (52), which starved it */
#define WAIT_LIMIT_MS 4000     /* give up a read after this long without progress */
#define URGENT_LEAD_MS 4000    /* Apple's cache less than this far ahead: decode at full priority */
#define RELAXED_LEAD_MS 6000   /* every stream this far ahead: only use idle CPU */
#define BOOST_WAIT_MS 500      /* a read waiting this long boosts the worker regardless */
#define RELAXED_PRIORITY 100   /* RTXC, lower is more urgent: below window drawing (52)
                                * and the UI, above idle (126) */
#define RELAXED_NAP_MS 4       /* without priority control: at least this long between blocks */
#define RELAXED_SHARE 3        /* ... and at most 1/RELAXED_SHARE of the CPU */
#define REREAD_FRAMES 8192     /* kept intact behind the reader, for Apple's re-reads */

typedef void (*sleep_fn)(uint32_t milliseconds);
typedef void *(*task_create_fn)(const char *name, void (*entry)(void), const char *args,
                                uint32_t priority_class, uint32_t stack, int a, int b);
#define OSOS_GAME_SLEEP 0x082bd9b8   /* GameSystem_Sleep, milliseconds */
#define OSOS_TASK_CREATE 0x080dee9c  /* name, entry, args, class, stack, 0, 0 */

enum { FREE, ACTIVE, DETACHING };

struct pump {
    volatile int state;
    volatile int busy;           /* the worker is inside this stream's decoder */
    volatile int orphaned;       /* detached while busy: the worker closes it */
    struct pcm_stream *pcm;
    uint32_t channels, total;
    int16_t *ring;
    volatile uint32_t base;      /* oldest frame still in the ring */
    volatile uint32_t write;     /* next frame the worker produces */
    volatile uint32_t read;      /* frames before this may be overwritten */
    volatile uint32_t seek_req, seek_ack, seek_target;
    volatile int eof;
    volatile int waiting;        /* a reader is blocked on this stream */
    uint32_t rate;
    volatile uint32_t lead_start_ms, lead_start_frame; /* for Apple's lead estimate */
    volatile uint32_t delivered;                        /* furthest frame handed out */
    uint32_t traced_ms;
};

static uint32_t now_ms(void)
{
    return trace_now() / 1000;
}

/* How far Apple's cache is ahead of playback, estimated as audio handed out
 * since the stream (or last seek) started minus the time that has passed. */
static int32_t lead_ms(const struct pump *p)
{
    uint32_t audio = (p->delivered - p->lead_start_frame) / (p->rate / 1000);
    return (int32_t)audio - (int32_t)(now_ms() - p->lead_start_ms);
}

static struct pump slots[MAX_STREAMS];

/* Counters since boot, shown in File Info (RAM only: no file writes). */
struct pump_stats pump_stats = {.min_lead_ms = 0x7fffffff};
static volatile int worker_state; /* 0 none, 1 running, -1 failed */
static int16_t block[BLOCK_FRAMES * 2];

#ifdef CODEC_HOST_TEST /* host harness: threads and sleep from the test program */
void host_nap(uint32_t ms);
void *host_task_create(void (*entry)(void));
#define NAP(ms) host_nap(ms)
#define TASK_CREATE(entry) host_task_create(entry)
#else
#define NAP(ms) ((sleep_fn)OSOS_GAME_SLEEP)(ms)
#define TASK_CREATE(entry) \
    ((task_create_fn)OSOS_TASK_CREATE)("CodecDecodeTask", entry, 0, WORKER_CLASS, WORKER_STACK, 0, 0)
#endif

static void nap(uint32_t ms)
{
    NAP(ms);
}

/* The worker's RTXC priority. Relaxed, it sits below the UI and only gets
 * the CPU nobody else wants, so scrolling stays as smooth as with MP3. It
 * cannot notice from down there that Apple's cache is running low while the
 * UI keeps the CPU busy, so the reader boosts it back (pump_read). Task
 * control blocks are 52 bytes from 0x08a2cbc8, indexed by task number, with
 * the priority at +0x24; the current one is at 0x2200adb4. */
static uint32_t worker_task, worker_priority, worker_tcb;
static volatile uint32_t *worker_level; /* its live priority, in the TCB */
static int io_depth, io_raised; /* pump_io_enter nesting; it raised the worker */
static volatile int worker_urgent = 1;

#ifndef CODEC_HOST_TEST
#define RTXC_CURRENT (*(volatile uint32_t *)0x2200adb4)
#define RTXC_TCBS 0x08a2cbc8u
#define RTXC_TCB_BYTES 52u
#define RTXC_TASKS 64u
typedef void (*defpriority_fn)(uint32_t task, uint32_t priority);
#define OSOS_DEFPRIORITY 0x0802cff8  /* KS_defpriority: thunk to 0x22003bec (service 27) */

static void priority_init(void)
{
    uint32_t tcb = RTXC_CURRENT, offset = tcb - RTXC_TCBS;
    if (offset && offset % RTXC_TCB_BYTES == 0 && offset / RTXC_TCB_BYTES < RTXC_TASKS) {
        uint32_t priority = *(volatile uint32_t *)(tcb + 0x24);
        if (priority >= 1 && priority < RELAXED_PRIORITY) {
            worker_priority = priority;
            worker_level = (volatile uint32_t *)(tcb + 0x24);
            worker_task = offset / RTXC_TCB_BYTES;
            worker_tcb = tcb;
        }
    }
    trace("decode worker: task %u, priority %u", worker_task, worker_priority);
}

/* Compares against the live priority rather than a flag, so a boost from the
 * reader racing a relax from the worker cannot leave the two out of step. */
static void set_urgent(int urgent)
{
    worker_urgent = urgent;
    uint32_t want = urgent ? worker_priority : RELAXED_PRIORITY;
    if (!worker_task || *worker_level == want)
        return;
    ((defpriority_fn)OSOS_DEFPRIORITY)(worker_task, want);
    if (urgent)
        pump_stats.boosts++;
}
/* The relaxed worker must not hold anything Apple's tasks share: from below
 * the UI it may not run again while the UI keeps the CPU busy, and whoever
 * waits on what it holds (filesystem, heap) then waits with it. Opening the
 * Genius Mixes while an Opus track played froze the UI that way. So file
 * access and allocation run at the worker's own priority; only decoding,
 * which touches nothing shared, runs relaxed. Other tasks: no effect. */
void pump_io_enter(void)
{
    if (!worker_task || RTXC_CURRENT != worker_tcb || io_depth++)
        return;
    io_raised = *worker_level != worker_priority;
    if (io_raised)
        ((defpriority_fn)OSOS_DEFPRIORITY)(worker_task, worker_priority);
}

void pump_io_leave(void)
{
    if (!worker_task || RTXC_CURRENT != worker_tcb || !io_depth || --io_depth)
        return;
    if (io_raised && !worker_urgent)
        ((defpriority_fn)OSOS_DEFPRIORITY)(worker_task, RELAXED_PRIORITY);
    io_raised = 0;
}
#else
void pump_io_enter(void)
{
}

void pump_io_leave(void)
{
}

static void priority_init(void)
{
}

static void set_urgent(int urgent)
{
    worker_urgent = urgent;
}
#endif

static void barrier(void)
{
    __asm__ volatile("" ::: "memory");
}

/* Apple's CPU governor picks one of four levels: 108, 54, 18 or 9 MHz
 * (cdiv 2/4/12/24 of 216 MHz; table at 0x2200add8). Any of request bits
 * 0x02, 0x04, 0x40 forces 108 MHz; while only audio plays it settles lower,
 * and our decoders then fall behind. Hold bit 0x02 (also the "game running"
 * request) while a stream is open, re-asserting it if someone clears it, and
 * release it only if we were the one that set it. */
#ifndef CODEC_HOST_TEST
#define CPU_LEVEL (*(volatile uint32_t *)0x2200add4)
#define CPU_REQUESTS (*(volatile uint32_t *)0x2200af7c)
#define CPU_FULL_SPEED 0x02u
typedef void (*cpu_request_fn)(int set, uint32_t bits);
typedef void (*cpu_apply_fn)(void);
#define OSOS_CPU_REQUEST 0x0802d110  /* thunk to 0x22004470 */
#define OSOS_CPU_APPLY 0x0802d218    /* thunk to the governor, 0x220029ac */
static int cpu_held;

static void cpu_hold(int want)
{
    if (want && !(CPU_REQUESTS & CPU_FULL_SPEED)) {
        ((cpu_request_fn)OSOS_CPU_REQUEST)(1, CPU_FULL_SPEED);
        ((cpu_apply_fn)OSOS_CPU_APPLY)();
        cpu_held = 1;
    } else if (!want && cpu_held) {
        cpu_held = 0;
        ((cpu_request_fn)OSOS_CPU_REQUEST)(0, CPU_FULL_SPEED);
        ((cpu_apply_fn)OSOS_CPU_APPLY)();
    }
    if (want && CPU_LEVEL < 4)
        pump_stats.level_samples[CPU_LEVEL]++;
}

uint32_t pump_cpu_level(void)
{
    return CPU_LEVEL;
}

uint32_t pump_cpu_requests(void)
{
    return CPU_REQUESTS;
}
#else
static void cpu_hold(int want)
{
    (void)want;
}
#endif

/* One unit of work for a stream; returns 1 if anything was done. */
static int step(struct pump *p)
{
    if (p->seek_req != p->seek_ack) {
        uint32_t target = p->seek_target, req = p->seek_req;
        barrier();
        pcm_seek(p->pcm, target);
        p->eof = 0;
        p->base = p->write = p->read = target;
        barrier();
        p->seek_ack = req;
        return 1;
    }
    if (p->eof || p->write >= p->total)
        return 0;
    /* Leave REREAD_FRAMES behind the reader untouched (see pump_read). */
    uint32_t used = p->write - p->read;
    if (used + BLOCK_FRAMES > RING_FRAMES - REREAD_FRAMES)
        return 0;
    uint32_t t0 = trace_now();
    int n = pcm_read(p->pcm, block, BLOCK_FRAMES);
    pump_stats.decode_us += trace_now() - t0;
    if (n > 0)
        pump_stats.decoded_ms += (uint32_t)n * 1000u / p->rate;
    if (n <= 0) {
        /* damaged or short file: silence up to the declared length */
        n = (int)(p->total - p->write < BLOCK_FRAMES ? p->total - p->write : BLOCK_FRAMES);
        memset(block, 0, (size_t)n * p->channels * 2);
        if (n <= 0) {
            p->eof = 1;
            return 1;
        }
    }
    uint32_t at = p->write % RING_FRAMES, first = RING_FRAMES - at;
    if (first > (uint32_t)n)
        first = (uint32_t)n;
    memcpy(p->ring + at * p->channels, block, first * p->channels * 2);
    memcpy(p->ring, block + first * p->channels, ((uint32_t)n - first) * p->channels * 2);
    barrier();
    p->write += (uint32_t)n;
    if (p->write - p->base > RING_FRAMES)
        p->base = p->write - RING_FRAMES;
    return 1;
}

static void worker(void)
{
    priority_init();
    worker_state = 1;
    for (;;) {
        int worked = 0;
        /* Apple's read-ahead blocks on us in long bursts even when its cache
         * holds many seconds; only a short lead is urgent. With some lead in
         * hand the worker drops below the UI, with hysteresis so it does not
         * flip on every block. */
        int open = 0, short_lead = 0, long_lead = 1;
        for (int i = 0; i < MAX_STREAMS; i++) {
            if (slots[i].state == ACTIVE) {
                open = 1;
                int32_t lead = lead_ms(&slots[i]);
                short_lead |= lead < URGENT_LEAD_MS;
                long_lead &= lead >= RELAXED_LEAD_MS;
            }
        }
        if (short_lead || !open)
            set_urgent(1);
        else if (long_lead)
            set_urgent(0);
        int urgent = worker_urgent;
        cpu_hold(open);
        uint32_t started = trace_now();
        /* Streams a reader is waiting on come first; decoding ahead for the
         * others (e.g. a pre-loaded next track) only uses what is left. */
        for (int pass = 0; pass < 2 && !worked; pass++) {
            for (int i = 0; i < MAX_STREAMS; i++) {
                struct pump *p = &slots[i];
                if (p->state == DETACHING && p->orphaned) {
                    /* its owner gave up waiting for us: finish the close here */
                    pcm_close(p->pcm);
                    p->pcm = 0;
                    free(p->ring);
                    p->ring = 0;
                    p->orphaned = 0;
                    barrier();
                    p->state = FREE;
                    continue;
                }
                if (p->state != ACTIVE || (pass == 0 && !p->waiting))
                    continue;
                p->busy = 1;
                barrier();
                if (p->state == ACTIVE)
                    worked |= step(p);
                barrier();
                p->busy = 0;
            }
        }
        if (!worked) {
            nap(open ? 2 : 20); /* idle: no stream to serve */
        } else if (!urgent && !worker_task) {
            /* no priority control: rest (RELAXED_SHARE - 1) times as long as the block took */
            uint32_t ms = (trace_now() - started) / 1000 * (RELAXED_SHARE - 1);
            nap(ms > RELAXED_NAP_MS ? ms : RELAXED_NAP_MS);
        }
    }
}

static int ensure_worker(void)
{
    if (worker_state == 0) {
        worker_state = -1;
        void *t = TASK_CREATE(worker);
        trace("decode worker %s", t ? "created" : "could not be created");
        if (t) {
            for (int i = 0; i < 200 && worker_state != 1; i++)
                nap(5);
            if (worker_state != 1) {
                trace("decode worker did not start");
                worker_state = -1;
            }
        }
    }
    return worker_state == 1;
}

struct pump *pump_attach(struct pcm_stream *pcm, uint32_t channels, uint32_t total,
                         uint32_t rate)
{
    if (!ensure_worker())
        return 0;
    for (int i = 0; i < MAX_STREAMS; i++) {
        struct pump *p = &slots[i];
        if (p->state != FREE)
            continue;
        p->ring = malloc((size_t)RING_FRAMES * channels * 2);
        if (!p->ring)
            return 0;
        p->pcm = pcm;
        p->channels = channels;
        p->total = total;
        p->base = p->write = p->read = 0;
        p->seek_req = p->seek_ack = 0;
        p->eof = 0;
        p->busy = 0;
        p->orphaned = 0;
        p->waiting = 0;
        p->rate = rate ? rate : 44100;
        p->lead_start_ms = now_ms();
        p->lead_start_frame = p->delivered = 0;
        barrier();
        p->state = ACTIVE;
        return p;
    }
    trace("decode worker: all %d stream slots busy", MAX_STREAMS);
    return 0;
}

/* Copy up to `frames` frames starting at `frame`. Returns the count, or 0 if
 * nothing could be produced (end of stream, or the worker stalled). */
uint32_t pump_read(struct pump *p, uint32_t frame, int16_t *out, uint32_t frames)
{
    uint32_t waited = 0, entered = now_ms();
    for (;;) {
        /* Frames more than REREAD_FRAMES behind the reader may be mid-overwrite. */
        uint32_t oldest = p->read > REREAD_FRAMES ? p->read - REREAD_FRAMES : 0;
        if (oldest < p->base)
            oldest = p->base;
        if (frame < oldest || frame > p->write + RING_FRAMES / 2) {
            /* not in (or near) the ring: ask the worker to seek */
            if (p->seek_req == p->seek_ack) {
                if (frame > p->write)
                    pump_stats.seeks_forward++;
                else
                    pump_stats.seeks_back++;
                trace("pump %x: seek to %u (ring %u..%u, read %u)", (uint32_t)p, frame, p->base,
                      p->write, p->read);
                p->seek_target = frame;
                p->lead_start_ms = now_ms();
                p->lead_start_frame = p->delivered = frame;
                barrier();
                p->seek_req++;
            }
        } else {
            /* Frames before this may be reused; never past what is decoded, or
             * the worker would see a negative fill level and stall. */
            uint32_t keep = frame < p->write ? frame : p->write;
            if (keep > p->read)
                p->read = keep;
            barrier();
            if (frame < p->write) {
                uint32_t n = p->write - frame;
                if (n > frames)
                    n = frames;
                uint32_t at = frame % RING_FRAMES, first = RING_FRAMES - at;
                if (first > n)
                    first = n;
                memcpy(out, p->ring + at * p->channels, first * p->channels * 2);
                memcpy(out + first * p->channels, p->ring, (n - first) * p->channels * 2);
                p->waiting = 0;
                uint32_t ms = now_ms() - entered;
                if (ms > pump_stats.max_wait_ms)
                    pump_stats.max_wait_ms = ms;
                if (ms >= 100)
                    pump_stats.long_waits++;
                int32_t lead = lead_ms(p);
                /* Apple's estimated buffer, once the stream has settled */
                if (now_ms() - p->lead_start_ms > 5000 && lead < pump_stats.min_lead_ms)
                    pump_stats.min_lead_ms = lead;
                if (ms >= 50)
                    trace("pump %x: waited %u ms for %u, lead %d ms", (uint32_t)p, ms, frame, lead);
                if (now_ms() - p->traced_ms >= 5000) {
                    p->traced_ms = now_ms();
                    trace("pump %x: frame %u, lead %d ms", (uint32_t)p, frame, lead);
                }
                if (frame + n > p->delivered)
                    p->delivered = frame + n;
                return n;
            }
            if (p->eof || frame >= p->total) {
                p->waiting = 0;
                return 0;
            }
        }
        p->waiting = 1;
        /* The worker may be relaxed below a busy UI: bring it back up if
         * Apple's cache is getting short or this read has waited too long. */
        if (lead_ms(p) < URGENT_LEAD_MS || now_ms() - entered >= BOOST_WAIT_MS)
            set_urgent(1);
        nap(1);
        if (++waited > WAIT_LIMIT_MS) {
            trace("decode worker: read of frame %u timed out", frame);
            pump_stats.timeouts++;
            p->waiting = 0;
            return 0;
        }
    }
}

int pump_detach(struct pump *p)
{
    if (!p)
        return 1;
    p->state = DETACHING;
    barrier();
    /* The worker only enters a stream that is ACTIVE (it sets busy, then
     * checks), so once busy is clear it will not touch this one again. */
    for (int i = 0; i < 2000 && p->busy; i++)
        nap(1);
    if (p->busy) {
        /* Still decoding, e.g. a file read held up while the disk switches
         * to USB mode. Freeing now would pull the decoder out from under it,
         * so the worker closes the stream once it gets back. The slot stays
         * DETACHING (not reusable) until then. */
        p->orphaned = 1;
        return 0;
    }
    free(p->ring);
    p->ring = 0;
    barrier();
    p->state = FREE;
    return 1;
}
