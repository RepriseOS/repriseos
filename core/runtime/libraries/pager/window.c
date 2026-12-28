/* SPDX-License-Identifier: GPL-3.0-only */

/* The pager's window: RVX_PAGER_WINDOW_BYTES of addresses at RVX_PAGER_WINDOW,
 * which Apple's section map leaves unmapped. The pager maps them with 4 KiB
 * pages. FRAMES pages are in memory at a time, more in a sort. The others are in
 * /Reprise/Cache/Core/library.swap, each at its own offset. The file has the
 * window's size from the start, so every later write lands on reserved space.
 *
 * A data abort on a page outside memory comes to pager_abort
 * (resident/panic/panic.S). A task with interrupts on continues in
 * pager_resume. It loads the page on the task's own stack and may wait for
 * the disk there. Then the task runs the instruction again. An interrupt
 * handler and code that masks interrupts end on the panic screen: they have
 * no way to wait for the disk.
 *
 * A sort of an order reads the titles in random order. It takes more frames
 * from the heap (pager_sort_begin). Each page loads once when all of them fit.
 *
 * A page leaves its frame for the next one in turn. It goes to the file only
 * when its bytes changed, which a hash tells. Each page read from the file is
 * checked against the hash of what was written. A failed read or write ends
 * on the panic screen, since the page's bytes are lost.
 *
 * Apple's flush of a volume waits until every file on it is closed. The swap
 * file closes before each flush (pager_drain) and opens again for the next
 * page that needs it.
 *
 * The D-cache works by virtual address. A frame has two: its heap address,
 * which the pager and the disk driver use, and its window address. Before one
 * of them is used, the lines of the other are written back and dropped.
 *
 * Tested in the emulator, which has no caches. */

#include "pager.h"
#include "osos.h"
#include "native/path.h"
#include "resident/patch.h"
#include "rv_api.h"

#define SWAP_FOLDER "/Reprise/Cache/Core"
#define SWAP_FILE SWAP_FOLDER "/library.swap"
#define SECTIONS RVX_PAGER_SECTIONS
#define SECTION_PAGES 256u
/* ARMv5 translation tables: a first-level entry for a second-level table in
 * domain 0, and a 4 KiB page that every mode reads and writes, cached and
 * buffered. */
#define L1_TABLE 0x11u
#define L2_PAGE 0xffeu
/* Data fault status: an empty first-level entry, an empty second-level entry. */
#define FAULT_SECTION 0x5u
#define FAULT_PAGE 0x7u
#define STATUS_MODE 0x1fu
#define STATUS_SVC 0x13u
#define STATUS_THUMB 0x20u
#define STATUS_IRQ_OFF 0x80u
/* Faults in a row on one address whose page is in memory. */
#define STALE_LIMIT 64u
/* A bank's heap block has room to start its frames on a page boundary. */
#define BANK_BYTES ((BANK_FRAMES + 1) * PAGE)
#define DRAIN_POLL_MS 10
/* A page waits this long for the end of a volume flush. */
#define DRAIN_WAIT_MS 5000
/* The swap file leaves this much of the disk free when it grows. */
#define DISK_MARGIN_BYTES 0x1000000u

/* The titles take one of the first two areas and the orders the other. The
 * length of the titles is the size that differs most between two libraries of
 * one track count. */
const struct area pager_areas[AREAS] = {
    [AREA_FIRST] = {0, 3072},
    [AREA_SECOND] = {3072, 3072},
    [AREA_THUMBS] = {6144, 2048},
};
_Static_assert(6144 + 2048 == PAGES, "the areas fill the window");

struct pager *pager;
static uint32_t mutex[Mutex_bytes / 4];
static uint8_t mutex_ready, failed;
/* The count of volume flushes in progress. The swap file stays closed for
 * them. */
static volatile uint8_t draining;
/* The pager gave up. Its abort handler passes every fault to the panic
 * screen. */
static uint8_t dead;

#define CPU PATCH_ARM __attribute__((naked, noinline, used)) static
#define UNUSED __attribute__((unused))

CPU uint32_t fault_status(void)
{
    __asm__("mrc p15, 0, r0, c5, c0, 0\n"
            "bx lr\n");
}

CPU uint32_t fault_address(void)
{
    __asm__("mrc p15, 0, r0, c6, c0, 0\n"
            "bx lr\n");
}

CPU uint32_t saved_status(void)
{
    __asm__("mrs r0, spsr\n"
            "bx lr\n");
}

CPU void set_saved_status(UNUSED uint32_t status)
{
    __asm__("msr spsr_cxsf, r0\n"
            "bx lr\n");
}

/* Writes the D-cache lines of start..end back to memory. */
CPU void clean(UNUSED const void *start, UNUSED const void *end)
{
    __asm__("bic r0, r0, #31\n"
            "1: mcr p15, 0, r0, c7, c10, 1\n"
            "add r0, r0, #32\n"
            "cmp r0, r1\n"
            "blo 1b\n"
            "mov r0, #0\n"
            "mcr p15, 0, r0, c7, c10, 4\n"
            "bx lr\n");
}

/* Writes the D-cache lines of start..end back to memory and drops them. */
CPU void flush(UNUSED const void *start, UNUSED const void *end)
{
    __asm__("bic r0, r0, #31\n"
            "1: mcr p15, 0, r0, c7, c14, 1\n"
            "add r0, r0, #32\n"
            "cmp r0, r1\n"
            "blo 1b\n"
            "mov r0, #0\n"
            "mcr p15, 0, r0, c7, c10, 4\n"
            "bx lr\n");
}

CPU void tlb_drop(UNUSED const void *address)
{
    __asm__("mcr p15, 0, r0, c8, c7, 1\n"
            "bx lr\n");
}

CPU void tlb_drop_all(void)
{
    __asm__("mov r0, #0\n"
            "mcr p15, 0, r0, c8, c7, 0\n"
            "bx lr\n");
}

PATCH_ARM __attribute__((naked, used)) static void pager_resume(void);

/* FNV-1a over the page's words. The rotation carries a word's top bits into
 * the low bits of the sum. */
static uint32_t hash(const uint8_t *page)
{
    const uint32_t *words = (const uint32_t *)page;
    uint32_t h = 0x811c9dc5u;
    for (uint32_t i = 0; i < PAGE / 4; i++) {
        h = (h ^ words[i]) * 0x01000193u;
        h = h << 15 | h >> 17;
    }
    return h;
}

static int in_file(const struct pager *g, uint32_t page)
{
    return g->in_file[page / 32] >> (page % 32) & 1;
}

static void set_in_file(struct pager *g, uint32_t page, int on)
{
    if (on)
        g->in_file[page / 32] |= 1u << (page % 32);
    else
        g->in_file[page / 32] &= ~(1u << (page % 32));
}

static uint8_t *page_aligned(uint8_t *block)
{
    return (uint8_t *)(((uintptr_t)block + PAGE - 1) & ~(uintptr_t)(PAGE - 1));
}

static uint8_t *frame_at(const struct pager *g, uint32_t f)
{
    if (f < FRAMES)
        return g->frames + f * PAGE;
    f -= FRAMES;
    return page_aligned(g->banks[f / BANK_FRAMES]) + f % BANK_FRAMES * PAGE;
}

/* 1 when frame f lies right behind frame f - 1 in memory. */
static int follows(const struct pager *g, uint32_t f)
{
    return f < g->frame_count && (f < FRAMES || (f - FRAMES) % BANK_FRAMES);
}

static uint32_t area_of(uint32_t page)
{
    uint32_t a = 0;
    while (a + 1 < AREAS && page >= pager_areas[a + 1].first)
        a++;
    return a;
}

/* 0 and a handle when the swap file is open. It waits for the end of a
 * flush of the volume first (pager_drain). The flush waits for every task to
 * close its files. A task that waits here with a file open holds the flush
 * up, and DRAIN_WAIT_MS ends that. For writing, File_OpenLegacyPath answers
 * 0 for a file it failed to make as well. The size call tells the two
 * apart. */
static int file_open(void **file, uint32_t *size)
{
    struct osos_path path;
    for (uint32_t waited = 0; draining; waited += DRAIN_POLL_MS) {
        if (waited >= DRAIN_WAIT_MS)
            return -1;
        NATIVE_CALL(Scheduler_YieldOrDelay)(DRAIN_POLL_MS);
    }
    osos_path_init(&path, SWAP_FILE);
    if (osos_file_open(&path, RV_FILE_READ | RV_FILE_WRITE, file))
        return -1;
    if (!osos_file_size(*file, size))
        return 0;
    osos_file_close(*file);
    *file = NULL;
    return -1;
}

/* The open file at the offset of `page`, or NULL. A flush of the volume
 * closed the file (pager_drain). It opens again once the flush is over. */
static void *file_at(struct pager *g, uint32_t page)
{
    uint32_t size;
    if (!g->file) {
        if (file_open(&g->file, &size))
            return NULL;
        g->reopens++;
        if (size < RVX_PAGER_WINDOW_BYTES) {
            osos_file_close(g->file);
            g->file = NULL;
            return NULL;
        }
    }
    return osos_file_seek(g->file, (uint64_t)page * PAGE, 0) ? NULL : g->file;
}

static int file_write(struct pager *g, uint32_t page, const void *data, uint32_t bytes)
{
    uint32_t written = 0;
    void *file = file_at(g, page);
    return file && !osos_file_write(file, data, bytes, &written) && written == bytes;
}

static void l1_write(const struct pager *g);

/* Ends on the panic screen with a data abort on the window's first address.
 * The crash record then names the pager, and the next start loads the
 * library without it (runtime/memory/paging.c). */
static void die(void)
{
    cfw_rvx_lock();
    dead = 1;
    l1_write(NULL);
    for (;;)
        (void)*(volatile uint32_t *)RVX_PAGER_WINDOW;
}

/* Mutex_Lock answers 0 once the task holds the mutex. Any other answer ends
 * on the panic screen: the tables take one task at a time. */
void pager_lock(void)
{
    if (NATIVE_CALL(Mutex_Lock)(mutex))
        die();
}

void pager_unlock(void)
{
    NATIVE_CALL(Mutex_Unlock)(mutex);
}

static uint32_t l1_entry(const struct pager *g, uint32_t section)
{
    return (uint32_t)(g->tables + section * SECTION_PAGES) | L1_TABLE;
}

static uint32_t *l1_window(void)
{
    return (uint32_t *)MMU_TRANSLATION_TABLE + (RVX_PAGER_WINDOW >> 20);
}

/* 1 when every first-level entry of the window is empty or the pager's. */
static int l1_free(const struct pager *g)
{
    const uint32_t *l1 = l1_window();
    for (uint32_t s = 0; s < SECTIONS; s++)
        if (l1[s] && (!g || l1[s] != l1_entry(g, s)))
            return 0;
    return 1;
}

static void l1_write(const struct pager *g)
{
    uint32_t *l1 = l1_window();
    for (uint32_t s = 0; s < SECTIONS; s++)
        l1[s] = g ? l1_entry(g, s) : 0;
    clean(l1, l1 + SECTIONS);
    tlb_drop_all();
}

/* The page's window address answers from the frame. The frame's heap lines
 * go to memory first. The window lines of the page went at its unmap. */
static void map(struct pager *g, uint32_t page, uint8_t *frame)
{
    flush(frame, frame + PAGE);
    g->tables[page] = (uint32_t)frame | L2_PAGE;
    clean(g->tables + page, g->tables + page + 1);
    tlb_drop(pager_address(page));
}

/* The page's window address faults from here on. Interrupts stay off from
 * the flush of its lines to the end of the mapping. A task that wrote the
 * page in between would leave its bytes in the cache, and the frame goes to
 * another page. */
static void unmap(struct pager *g, uint32_t page)
{
    uint8_t *address = pager_address(page);
    uint32_t irq = cfw_rvx_lock();
    flush(address, address + PAGE);
    g->tables[page] = 0;
    clean(g->tables + page, g->tables + page + 1);
    tlb_drop(address);
    cfw_rvx_unlock(irq);
}

/* In abort mode with interrupts off, from panic.S for every data abort while
 * the pager runs. `frame` holds the registers Apple's vector saved: r0 to r12
 * and the abort mode's LR. 1 when the access can run again, 0 for the panic
 * screen. */
static int pager_abort(uint32_t *frame)
{
    struct pager *g = pager;
    uint32_t status = fault_status() & 0xf;
    uint32_t offset = fault_address() - RVX_PAGER_WINDOW;
    if (!g || dead || offset >= RVX_PAGER_WINDOW_BYTES ||
        (status != FAULT_PAGE && status != FAULT_SECTION))
        return 0;
    /* MMU_Setup builds the first-level table again when the iPod wakes
     * (Hibernate_Resume). The window's entries go back in at the first fault. */
    if (l1_window()[offset >> 20] != l1_entry(g, offset >> 20)) {
        if (!l1_free(g))
            return 0;
        l1_write(g);
        g->reinstalls++;
        return 1;
    }
    /* A task runs in SVC mode. An interrupt handler runs in SVC mode too,
     * and IRQ_Nesting counts it. */
    uint32_t saved = saved_status();
    if ((saved & STATUS_MODE) != STATUS_SVC || (saved & STATUS_IRQ_OFF) ||
        *(volatile uint8_t *)ADDR_IRQ_Nesting || g->pending_busy) {
        g->refused++;
        return 0;
    }
    g->active_fills++;
    g->faults++;
    g->pending_address = RVX_PAGER_WINDOW + offset;
    g->pending_pc = frame[13] - 8;
    g->pending_status = saved;
    g->pending_busy = 1;
    /* Apple's vector returns to LR - 8. pager_resume starts in ARM state with
     * interrupts off and takes the pending words before it turns them on. */
    frame[13] = (uint32_t)pager_resume + 8;
    set_saved_status((saved & ~STATUS_THUMB) | STATUS_IRQ_OFF);
    return 1;
}

/* Takes page `page` out of frame f. With `keep` a changed page goes to the
 * file, and changed pages in the frames behind it go along in the same write
 * when they follow it in the window. Those stay in their frames. Their
 * mapping is off while their bytes are hashed and written, so a task that
 * writes one of them waits in pager_fill for the lock. Without `keep` the
 * page reads as zeros again. */
static void evict(struct pager *g, uint32_t f, int keep)
{
    int32_t page = g->owner[f];
    if (page < 0)
        return;
    uint8_t *frame = frame_at(g, f);
    /* The map entry goes first: a fault on the page from here on waits for
     * the lock and loads it again. */
    g->map[page] = -1;
    g->owner[f] = -1;
    unmap(g, (uint32_t)page);
    if (!keep) {
        set_in_file(g, (uint32_t)page, 0);
        return;
    }
    uint32_t sum = hash(frame);
    if (sum == g->sums[f])
        return;
    uint32_t run = 1;
    while (follows(g, f + run) && g->owner[f + run] == page + (int32_t)run &&
           area_of((uint32_t)page + run) == area_of((uint32_t)page)) {
        unmap(g, (uint32_t)page + run);
        uint32_t next = hash(frame_at(g, f + run));
        if (next == g->sums[f + run]) {
            map(g, (uint32_t)page + run, frame_at(g, f + run));
            break;
        }
        g->sums[f + run] = next;
        run++;
    }
    if (!file_write(g, (uint32_t)page, frame, run * PAGE))
        die();
    g->checksums[page] = sum;
    set_in_file(g, (uint32_t)page, 1);
    for (uint32_t i = 1; i < run; i++) {
        g->checksums[(uint32_t)page + i] = g->sums[f + i];
        set_in_file(g, (uint32_t)page + i, 1);
        map(g, (uint32_t)page + i, frame_at(g, f + i));
    }
    g->writes++;
    g->written_pages += run;
}

/* 1 when the heap keeps RVX_GROW_HEAP_MARGIN beside `count` more banks and
 * `bytes`. */
static int banks_fit(uint32_t count, uint32_t bytes)
{
    return RV_FIELD(*(void **)ADDR_MainHeap, MainHeap_free_bytes, uint32_t) >=
           count * BANK_BYTES + bytes + RVX_GROW_HEAP_MARGIN;
}

int pager_sort_fits(uint32_t pages, uint32_t bytes)
{
    /* One more: another task may load pages of its own during the sort. */
    uint32_t count = (pages + BANK_FRAMES - 1) / BANK_FRAMES + 1;
    return count <= BANKS && banks_fit(count, bytes);
}

/* One more bank of frames, for a sort. */
static int add_bank(struct pager *g)
{
    uint32_t bank = (g->frame_count - FRAMES) / BANK_FRAMES;
    if (!g->sorts || g->no_room || bank == BANKS)
        return 0;
    if (banks_fit(1, 0))
        g->banks[bank] = NATIVE_CALL(Heap_Allocate)(BANK_BYTES);
    if (!g->banks[bank]) {
        g->no_room = 1;
        return 0;
    }
    g->frame_count += BANK_FRAMES;
    if (g->frame_count > g->most_frames)
        g->most_frames = g->frame_count;
    return 1;
}

/* Frees the banks. Their frames are empty. */
static void free_banks(struct pager *g)
{
    for (uint32_t bank = 0; bank < BANKS && g->banks[bank]; bank++) {
        NATIVE_CALL(Heap_Free)(g->banks[bank]);
        g->banks[bank] = NULL;
    }
    g->frame_count = FRAMES;
}

void pager_sort_begin(void)
{
    pager_lock();
    if (pager && !pager->sorts++)
        pager->no_room = 0;
    pager_unlock();
}

void pager_sort_end(void)
{
    pager_lock();
    struct pager *g = pager;
    /* `sorts` is 0 in a pager that started during the sort. */
    if (g && g->sorts && !--g->sorts) {
        for (uint32_t f = FRAMES; f < g->frame_count; f++)
            evict(g, f, 1);
        free_banks(g);
        g->hand %= FRAMES;
    }
    pager_unlock();
}

static int file_read(struct pager *g, uint32_t page, uint8_t *data, uint32_t bytes)
{
    uint32_t got = 0;
    void *file = file_at(g, page);
    return file && !osos_file_read(file, data, bytes, &got) && got == bytes;
}

/* The frame next in turn. A sort takes a new bank before a page has to leave. */
static uint32_t next_frame(struct pager *g)
{
    if (g->owner[g->hand] >= 0) {
        uint32_t next = g->frame_count;
        if (add_bank(g))
            g->hand = next;
    }
    return g->hand;
}

/* 1 when `page` is in the file and outside memory. */
static int loadable(const struct pager *g, uint32_t page)
{
    return page < PAGES && g->map[page] < 0 && in_file(g, page);
}

/* The pages to read with `page` into the frames from f on: their count and the
 * first one. A long read takes about as long as a page. A sort fills the empty
 * frames with pages around `page`. Else a page beside one in memory is part of
 * a walk over the file, and AHEAD_PAGES pages in its direction come along. */
static uint32_t pick_run(const struct pager *g, uint32_t page, uint32_t f,
                         uint32_t *first)
{
    uint32_t room = 1, count = 1;
    int up = 1, down = 1;
    if (g->sorts) {
        while (g->owner[f] < 0 && room < BANK_FRAMES && follows(g, f + room) &&
               g->owner[f + room] < 0)
            room++;
    } else {
        up = page > 0 && g->map[page - 1] >= 0;
        down = !up && page + 1 < PAGES && g->map[page + 1] >= 0;
        while (room < AHEAD_PAGES && follows(g, f + room))
            room++;
    }
    while (up && count < room && loadable(g, page + count))
        count++;
    while (down && count < room && page > 0 && loadable(g, page - 1)) {
        page--;
        count++;
    }
    *first = page;
    return count;
}

static void load(struct pager *g, uint32_t page)
{
    uint32_t f = next_frame(g), first = page, count = 1;
    int stored = in_file(g, page);
    if (stored)
        count = pick_run(g, page, f, &first);
    for (uint32_t i = 0; i < count; i++)
        evict(g, f + i, 1);
    if (!stored) {
        NATIVE_CALL(Memory_Zero)(frame_at(g, f), PAGE);
        g->zero_fills++;
    } else {
        /* Pages go to the file whole, so a short read is an error. */
        if (!file_read(g, first, frame_at(g, f), count * PAGE))
            die();
        g->reads++;
    }
    for (uint32_t i = 0; i < count; i++) {
        uint8_t *frame = frame_at(g, f + i);
        g->sums[f + i] = hash(frame);
        if (stored && g->sums[f + i] != g->checksums[first + i])
            die();
        map(g, first + i, frame);
        g->owner[f + i] = (int16_t)(first + i);
        g->map[first + i] = (int16_t)(f + i);
    }
    g->hand = (f + count) % g->frame_count;
    g->fills += count;
}

/* From pager_resume with interrupts off: stores the faulting code's CPSR and
 * address in the two words above the saved registers and returns the address
 * of the access. */
PATCH_ARM __attribute__((used)) static uint32_t pager_take(uint32_t *above)
{
    struct pager *g = pager;
    above[0] = g->pending_status;
    above[1] = g->pending_pc;
    g->pending_busy = 0;
    return g->pending_address;
}

/* On the faulting task, with its interrupts on. */
PATCH_ARM __attribute__((used)) static void pager_fill(uint32_t address)
{
    struct pager *g = pager;
    pager_lock();
    uint32_t page = (address - RVX_PAGER_WINDOW) / PAGE;
    if (g->map[page] < 0) {
        load(g, page);
        g->stale_run = 0;
    } else {
        /* Another task loaded the page, or wrote it to the file, between the
         * fault and the lock. The access runs again. A row of such faults on
         * one address means the tables are wrong. */
        tlb_drop((const void *)address);
        g->stale++;
        if (address != g->stale_address) {
            g->stale_address = address;
            g->stale_run = 0;
        }
        if (++g->stale_run > STALE_LIMIT)
            die();
    }
    uint32_t irq = cfw_rvx_lock();
    g->active_fills--;
    cfw_rvx_unlock(irq);
    pager_unlock();
}

/* The faulting task continues here with its own registers, in ARM state with
 * interrupts off. The frame on its stack: r0 to r12 and LR, then the CPSR and
 * the address of the instruction to run again. r5 keeps the frame while the
 * stack is aligned to 8 bytes for the calls. */
PATCH_ARM __attribute__((naked, used)) static void pager_resume(void)
{
    __asm__("sub sp, sp, #8\n"
            "push {r0-r12, lr}\n"
            "mov r5, sp\n"
            "bic sp, sp, #7\n"
            "add r0, r5, #56\n"
            "bl pager_take\n"
            /* The interrupt state of the faulting code. */
            "ldr r1, [r5, #56]\n"
            "mrs r2, cpsr\n"
            "bic r2, r2, #0xc0\n"
            "and r1, r1, #0xc0\n"
            "orr r2, r2, r1\n"
            "msr cpsr_c, r2\n"
            "bl pager_fill\n"
            "mrs r2, cpsr\n"
            "orr r2, r2, #0xc0\n"
            "msr cpsr_c, r2\n"
            "mov sp, r5\n"
            "ldr r0, [sp, #56]\n"
            "msr spsr_cxsf, r0\n"
            "pop {r0-r12, lr}\n"
            "add sp, sp, #4\n"
            "ldmfd sp!, {pc}^\n");
}

void pager_drop(uint32_t first, uint32_t end)
{
    struct pager *g = pager;
    for (uint32_t f = 0; f < g->frame_count; f++)
        if (g->owner[f] >= (int32_t)first && g->owner[f] < (int32_t)end)
            evict(g, f, 0);
    for (uint32_t page = first; page < end; page++)
        set_in_file(g, page, 0);
    if (first < end)
        g->dropped_pages += end - first;
}

int pager_store(uint32_t first, const uint8_t *data, uint32_t bytes)
{
    struct pager *g = pager;
    uint32_t whole = bytes / PAGE, pages = (bytes + PAGE - 1) / PAGE;
    /* A page of the range that is in a frame would go to the file after this
     * write. */
    pager_drop(first, first + pages);
    if (whole && !file_write(g, first, data, whole * PAGE))
        return 0;
    for (uint32_t i = 0; i < whole; i++)
        g->checksums[first + i] = hash(data + i * PAGE);
    if (whole < pages) {
        /* The last page ends behind the heap block. The frame next in turn
         * holds its bytes for the write and stays empty. */
        uint8_t *frame = frame_at(g, g->hand);
        evict(g, g->hand, 1);
        uint32_t rest = bytes - whole * PAGE;
        for (uint32_t i = 0; i < PAGE; i++)
            frame[i] = i < rest ? data[whole * PAGE + i] : 0;
        if (!file_write(g, first + whole, frame, PAGE))
            return 0;
        g->checksums[first + whole] = hash(frame);
    }
    for (uint32_t i = 0; i < pages; i++)
        set_in_file(g, first + i, 1);
    g->stored_pages += pages;
    return 1;
}

int pager_store_changed(uint32_t first, const uint8_t *data, uint32_t bytes,
                        uint8_t *scratch)
{
    struct pager *g = pager;
    uint32_t pages = (bytes + PAGE - 1) / PAGE;
    if (!file_read(g, first, scratch, pages * PAGE))
        return 0;
    for (uint32_t i = 0; i < pages * PAGE; i++)
        if (scratch[i] != (i < bytes ? data[i] : 0))
            return pager_store(first, data, bytes);
    pager_drop(first, first + pages);
    for (uint32_t i = 0; i < pages; i++) {
        g->checksums[first + i] = hash(scratch + i * PAGE);
        set_in_file(g, first + i, 1);
    }
    return 1;
}

static int fail(uint8_t *block, void *file)
{
    failed = 1;
    if (file)
        osos_file_close(file);
    if (block)
        NATIVE_CALL(Heap_Free)(block);
    return 0;
}

/* The file at the window's size. A file that is shorter grows by zeros, once:
 * it keeps its size over a restart. 0 when the disk has too little room or a
 * write fails. */
static int reserve(void *file, uint32_t size, uint8_t *zeros, uint32_t zero_bytes)
{
    if (size >= RVX_PAGER_WINDOW_BYTES)
        return 1;
    if (NATIVE_CALL(Disk_GetFreeBytes)() <
            (uint64_t)(RVX_PAGER_WINDOW_BYTES - size) + DISK_MARGIN_BYTES ||
        osos_file_seek(file, size, 0))
        return 0;
    while (size < RVX_PAGER_WINDOW_BYTES) {
        uint32_t n = RVX_PAGER_WINDOW_BYTES - size, written = 0;
        if (n > zero_bytes)
            n = zero_bytes;
        if (osos_file_write(file, zeros, n, &written) || written != n)
            return 0;
        size += n;
    }
    return 1;
}

void pager_retry(void)
{
    if (!mutex_ready) {
        NATIVE_CALL(Mutex_Init)(mutex);
        mutex_ready = 1;
    }
    failed = 0;
}

int pager_start(void)
{
    if (pager)
        return 1;
    if (failed || !l1_free(NULL))
        return 0;
    /* One block: the state, the frames on a page boundary, the tables on a
     * 1 KiB boundary behind them, then the per-page arrays. */
    uint32_t head = (sizeof(struct pager) + PAGE - 1) & ~(PAGE - 1);
    uint32_t bytes = head + PAGE + FRAMES * PAGE + PAGES * 4 + PAGES * 4 + PAGES * 2 +
                     PAGES / 8;
    uint8_t *block = NATIVE_CALL(Heap_AllocateZeroed)(bytes);
    if (!block)
        return fail(NULL, NULL);
    struct pager *g = (struct pager *)block;
    g->frames = page_aligned(block + head);
    g->frame_count = g->most_frames = FRAMES;
    g->tables = (uint32_t *)(g->frames + FRAMES * PAGE);
    g->checksums = g->tables + PAGES;
    g->map = (int16_t *)(g->checksums + PAGES);
    g->in_file = (uint32_t *)(g->map + PAGES);
    for (uint32_t i = 0; i < PAGES; i++)
        g->map[i] = -1;
    for (uint32_t i = 0; i < MAX_FRAMES; i++)
        g->owner[i] = -1;

    uint32_t size;
    NATIVE_CALL(Directory_CreateWithParents)(SWAP_FOLDER, 0);
    if (file_open(&g->file, &size))
        return fail(block, NULL);
    if (!reserve(g->file, size, g->frames, FRAMES * PAGE)) {
        /* A short file takes up the disk. The next start makes it again. */
        struct osos_path path;
        fail(block, g->file);
        osos_path_init(&path, SWAP_FILE);
        osos_file_delete(&path);
        return 0;
    }
    if (!pager_moves_bind())
        return fail(block, g->file);

    uint32_t irq = cfw_rvx_lock();
    clean(g->tables, g->tables + PAGES);
    l1_write(g);
    pager = g;
    rvx_pager_abort(pager_abort);
    cfw_rvx_unlock(irq);
    return 1;
}

int pager_stop(void)
{
    struct pager *g = pager;
    if (!g)
        return 1;
    uint32_t irq = cfw_rvx_lock();
    int busy = g->active_fills != 0;
    if (!busy) {
        rvx_pager_abort(NULL);
        pager = NULL;
        l1_write(NULL);
    }
    cfw_rvx_unlock(irq);
    if (busy)
        return 0;
    pager_moves_unbind();
    if (g->file)
        osos_file_close(g->file);
    free_banks(g);
    NATIVE_CALL(Heap_Free)(g);
    return 1;
}

/* The filter on FileVolume_DrainAndFlush(volume, ref). Apple's function marks
 * every open file of the volume as lost and waits until all of them are
 * closed. It runs before disk mode, before an unmount and before a restart.
 * The swap file closes first, for a flush of any volume. A page that needs
 * the file waits for the end of the flush. System_ReleaseVolumesForDiskMode
 * flushes the disk twice. */
u32 pager_drain(u32 volume, u32 ref, const void *next)
{
    pager_lock();
    /* Another task may have ended the pager before this one had the lock. */
    struct pager *g = pager;
    if (g && g->file) {
        osos_file_close(g->file);
        g->file = NULL;
    }
    uint32_t irq = cfw_rvx_lock();
    draining++;
    cfw_rvx_unlock(irq);
    pager_unlock();
    u32 status = rvx_next(next, volume, ref, 0, 0, 0, 0);
    irq = cfw_rvx_lock();
    draining--;
    cfw_rvx_unlock(irq);
    return status;
}
