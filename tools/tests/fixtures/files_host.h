/* SPDX-License-Identifier: GPL-3.0-only */
/* The file calls of the core on the host. The fixture defines a disk with
 * fake_open, fake_read, fake_write, fake_seek, fake_size, fake_close and
 * fake_delete first, then includes this. */
#define osos_file_open_status fake_open
#define osos_file_seek fake_seek
#define osos_file_read fake_read
#define osos_file_write fake_write
#define osos_file_size fake_size
#define osos_file_close fake_close
#define osos_file_delete fake_delete
#define osos_import_alloc(bytes) calloc(1, bytes)
#define osos_import_free free
#undef ADDR_Directory_CreateWithParents
#define ADDR_Directory_CreateWithParents ((uintptr_t)fake_create_folder)
static int fake_create_folder(const char *path, u32 flags);
#include "../../../core/runtime/services/async.c"
#include "../../../core/runtime/services/files.c"
#include "../../../core/runtime/services/names.c"

Pkg *rvx_packages;
/* The parts of the core that files do not reach. */
const unsigned char __payload_start[1], __payload_limit[1];
const struct rvx_trailer_spec rvx_trailer;
void (*volatile rvx_trace_probe)(u32 kind, u32 argument);

u32 cfw_rvx_lock(void)
{
    return 0;
}

void cfw_rvx_unlock(u32 s)
{
    (void)s;
}

u32 rvx_enter(const Pkg *p)
{
    (void)p;
    return 0;
}

void rvx_leave(u32 outer)
{
    (void)outer;
}

u32 rvx_hash(const char *s)
{
    return *s;
}

void rvx_count_alloc(Pkg *p, u32 bytes)
{
    p->live += bytes;
}

void rvx_count_free(Pkg *p, u32 bytes)
{
    p->live -= bytes;
}

void *rvx_alloc(Pkg *p, u32 bytes)
{
    (void)p;
    return malloc(bytes);
}

void rvx_free(Pkg *p, void *block)
{
    (void)p;
    free(block);
}

int rvx_decode(const uint8_t *in, u32 stored, uint8_t *out, u32 size)
{
    (void)in, (void)stored, (void)out, (void)size;
    return 0;
}

const uint8_t *rvx_boot_take(const Pkg *p, const struct entry *e)
{
    (void)p, (void)e;
    return NULL;
}

void rvx_boot_release(void)
{
}

const uint8_t *rvx_cache_take(const Pkg *p, const struct entry *e,
                              struct bitmap_cache **held)
{
    (void)p, (void)e, (void)held;
    return NULL;
}

const struct stored_bitmap *rvx_cache_find(const Pkg *p, u32 name, int theme,
                                           struct bitmap_cache **held)
{
    (void)p, (void)name, (void)theme, (void)held;
    return NULL;
}

void rvx_cache_release(struct bitmap_cache *cache)
{
    (void)cache;
}

void rvx_cache_renew(void)
{
}

void rvx_theme_changed(void)
{
}

static const char *writes_list;

int rvx_package_lists(const Pkg *p, struct rvx_lists *out)
{
    (void)p;
    *out = (struct rvx_lists){.writes = writes_list, .write_count = writes_list != NULL};
    return RVX_LISTS_OK;
}

const char *rvx_lists_text(const char *first, uint32_t count, uint32_t index)
{
    return index < count ? first : NULL;
}

uint32_t(rv_format)(char *out, uint32_t capacity, const char *format, ...)
{
    va_list arguments;
    va_start(arguments, format);
    int n = vsnprintf(out, capacity, format, arguments);
    va_end(arguments);
    return (uint32_t)n;
}

uint32_t(rv_log_write)(rv_extension_handle self, uint32_t level, const char *format, ...)
{
    (void)self, (void)level, (void)format;
    return 0;
}

int rvx_disk_running(void)
{
    return 0;
}

static int on_worker;

void rvx_note_file_task(void)
{
}

int rvx_on_file_task(void)
{
    return on_worker;
}

static void (*posted)(void);

void rvx_post_core(enum rvx_core_post place, void (*call)(void))
{
    assert(place == RVX_CORE_POST_FILES);
    posted = call;
}

static inline void deliver(void)
{
    void (*call)(void) = posted;
    posted = NULL;
    if (call)
        call();
}

uint32_t Clock_GetMicroseconds(void)
{
    return 0;
}

static int posts;
static jmp_buf idle;

void *Semaphore_Create(void)
{
    return &posts;
}

void *Process_SpawnLevel(const char *name, int (*fn)(int, char **), u32 stack, u32 level)
{
    assert(name && fn == worker_main && stack && level);
    return &posts;
}

void Semaphore_Wait(void *sem)
{
    assert(sem == &posts);
    if (!posts)
        longjmp(idle, 1);
    posts--;
}

void Semaphore_Post(void *sem)
{
    assert(sem == &posts);
    posts++;
}

static inline void run_worker(void)
{
    on_worker = 1;
    if (!setjmp(idle))
        worker_main(0, NULL);
    on_worker = 0;
}

/* The switches of Settings > Extensions, which async.c saves. */
void rvx_startup_save(void)
{
}

void rvx_logging_save(void)
{
}
