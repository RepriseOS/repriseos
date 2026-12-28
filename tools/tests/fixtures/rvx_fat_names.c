/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include <string.h>
#define _Static_assert(...)
#include "../../../core/runtime/internal.h"
#include "../../../rvx-sdk/rv_api.h"
#undef _Static_assert
/* The hook holds its handler in 32 bits, too few for a host address. */
struct test_hook {
    uintptr_t site, value;
    int priority, mode, reserved;
};
#define rvx_hook test_hook
#define u32 uintptr_t
#define rvx_bind_core(hook) ((void)(hook))
#include "../../../core/runtime/services/fat_names.c"
#undef u32

static char name[256];
static int calls;

u32 rvx_next(const void *next, u32 dst, u32 capacity, u32 entries, u32 slots, u32 e, u32 f)
{
    assert(next == name && dst == (u32)(uintptr_t)(name + strlen(name)));
    assert(capacity == sizeof name - strlen(name));
    assert(entries == 123 && slots == 2 && !e && !f);
    calls++;
    return 17;
}

static void check(const char *prefix, unsigned slots)
{
    strcpy(name, prefix);
    unsigned offset = slots * 13;
    assert(continue_name(name + offset, sizeof name - offset, 123, 2, name) == 17);
}

int main(void)
{
    check("Cafe-piano-mi", 1);
    check("Café-piano-mi", 1);
    check("東京音楽-Piano-Te", 1);
    check("01 - Demo Mix Café Étude - Orchestra Li", 3);
    assert(calls == 4);
    /* A full buffer keeps the converter's reserve. */
    memset(name, 'x', sizeof name);
    name[252] = 0;
    assert(continue_name(name + 208, 48, 123, 2, name) == (uintptr_t)(name + 252));
    assert(continue_name(name, 257, 123, 2, name) == (uintptr_t)name);
    assert(calls == 4);
    return 0;
}
