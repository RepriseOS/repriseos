/* SPDX-License-Identifier: GPL-3.0-only */
#include "runtime/internal.h"
#include "resident/panic/recovery.h"
#include "resident/settings/store.h"
#include "osos-2.0.5.h"
#include "rv_api.h"
#include "rv_debug.h"

#define CURRENT_TASK (*(void *volatile *)ADDR_Kernel_current_task)
/* rvx_enter's result when it left the marker alone. */
#define NOT_HELD (~0u)

/* The task that set cfw_rvx_running. */
static void *running_task;

/* The task that ran the boot. */
static void *ui_task;

void rvx_note_ui_task(void)
{
    ui_task = CURRENT_TASK;
}

int rvx_on_ui_task(void)
{
    return CURRENT_TASK == ui_task;
}

static void *file_task;

void rvx_note_file_task(void)
{
    file_task = CURRENT_TASK;
}

int rvx_on_file_task(void)
{
    return file_task && CURRENT_TASK == file_task;
}

void rvx_ui_call(const Pkg *p, const char *name)
{
    if (rvx_on_file_task())
        rv_log_error((rv_extension_handle)p, "%s called in work of rv_file_async", name);
}

u32 rvx_enter(const Pkg *p)
{
    void *task = CURRENT_TASK;
    u32 irq = cfw_rvx_lock();
    u32 outer = cfw_rvx_running;
    if (!p || (outer && running_task != task))
        outer = NOT_HELD;
    else {
        cfw_rvx_running = p->owner;
        running_task = task;
    }
    cfw_rvx_unlock(irq);
    return outer;
}

void rvx_leave(u32 outer)
{
    if (outer != NOT_HELD)
        cfw_rvx_running = outer;
}

/* The lookups run inside the exception handler over a heap the crash may have
 * damaged; the walk stops after this many packages. */
enum { WALK_LIMIT = 64 };

/* The package whose loaded module image holds `address`. */
static Pkg *owner_of(u32 address)
{
    unsigned walked = 0;
    for (Pkg *p = rvx_packages; p && walked < WALK_LIMIT; p = p->next, walked++) {
        if (!p->manifest || !p->modules)
            continue;
        for (u32 i = 0; i < p->manifest->modules; i++) {
            const struct rvx_module *m = p->modules + i;
            if (m->image && address - (u32)(uintptr_t)m->image < m->size)
                return p;
        }
    }
    return NULL;
}

/* The marked package when the crash is on the task that set the marker. */
static Pkg *running(void)
{
    unsigned walked = 0;
    if (running_task != CURRENT_TASK)
        return NULL;
    for (Pkg *p = rvx_packages; cfw_rvx_running && p && walked < WALK_LIMIT;
         p = p->next, walked++)
        if (p->owner == cfw_rvx_running && p->manifest)
            return p;
    return NULL;
}

static void copy_text(char *out, const char *in, u32 capacity)
{
    u32 i = 0;
    for (; i + 1 < capacity && in && in[i]; i++)
        out[i] = in[i];
    out[i] = 0;
}

/* The manifest string at `offset`, NULL when it runs past the string table. */
static const char *manifest_text(const Pkg *p, u32 offset)
{
    for (u32 i = offset; i < p->manifest->strings; i++)
        if (!p->strings[i])
            return p->strings + offset;
    return NULL;
}

int rvx_crash_owner(const struct panic_frame *f, struct cfw_crash_owner *out)
{
    Pkg *p = owner_of(f->exception_lr);
    if (!p)
        p = running();
    if (!p)
        p = owner_of(f->caller);
    for (u32 i = 0; !p && f->valid && i < 13; i++)
        p = owner_of(f->registers[i]);
    for (u32 i = 0; !p && i < f->stack_count && i < PANIC_STACK_WORDS; i++)
        p = owner_of(f->stack[i]);
    if (!p) {
        /* Apple's code while an interface shows: the next boot asks about it. */
        const struct rvx_trial_calls *trial = rvx_trial_library(0);
        u32 content = trial ? trial->on_screen() : 0;
        if (!content)
            return 0;
        *out = (struct cfw_crash_owner){.content = content};
        return 1;
    }
    out->hash = p->owner;
    out->size = p->bytes;
    out->content = p->hash;
    copy_text(out->id, p->id, sizeof out->id);
    copy_text(out->name, manifest_text(p, p->manifest->text[1]), sizeof out->name);
    copy_text(out->repository, manifest_text(p, p->manifest->text[6]),
              sizeof out->repository);
    const char *file = p->path;
    for (const char *c = p->path; *c; c++)
        if (*c == '/')
            file = c + 1;
    copy_text(out->file, file, sizeof out->file);
    return 1;
}

void rvx_quarantine(void)
{
    struct cfw_crash_mark marks[CFW_CRASH_MARKS];
    unsigned count = cfw_store_get(CFW_STORE_CRASHED, marks, sizeof marks) / sizeof *marks;
    for (unsigned i = 0; i < count; i++) {
        Pkg *p = rvx_packages;
        while (p && p->owner != marks[i].hash)
            p = p->next;
        if (p && p->bytes == marks[i].size && p->hash == marks[i].content) {
            p->state = 3;
            p->failure = RVX_FAIL_CRASHED;
        } else
            cfw_recovery_release(marks[i].hash);
    }
}
