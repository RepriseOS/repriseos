/* SPDX-License-Identifier: GPL-3.0-only */
/* What a screen's `prepare` decides about its push. */
#include <assert.h>
/* The firmware's addresses fit 32 bits, the host's do not. */
#pragma GCC diagnostic ignored "-Wpragmas"
#pragma GCC diagnostic ignored "-Wunknown-warning-option"
#pragma GCC diagnostic ignored "-Wint-to-pointer-cast"
#pragma GCC diagnostic ignored "-Wint-to-void-pointer-cast"
#pragma GCC diagnostic ignored "-Wpointer-to-int-cast"
#pragma GCC diagnostic ignored "-Wvoid-pointer-to-int-cast"
#define _Static_assert(...)
#include "../../../core/apple/osos.h"
#include "../../../core/resident/patch.h"
#undef PATCH_ARM
#define PATCH_ARM
#include "../../../core/runtime/internal.h"
#undef _Static_assert
#include "../../../core/runtime/ui/prepare.h"

static int answer, prepares, opens, releases, fails;
static int prepare(const struct context *ctx)
{
    assert(!ctx->controller && !ctx->leaving && ctx->arg == &answer && !opens);
    prepares++;
    return answer;
}
static void released(const struct context *ctx)
{
    assert(!ctx->controller && ctx->leaving && ctx->arg == &answer);
    releases++;
}
static const struct screen page;
static int open_page(struct frame *f, void *parent)
{
    assert(parent == &opens && f->ctx.controller == &prepares);
    opens++;
    f->screen = &page;
    return fails;
}
static uint8_t push(const struct screen *s, int says, int failing, int expected)
{
    static struct frame f;
    uint8_t ran = 0;
    f = (struct frame){.screen = s};
    f.ctx.arg = &answer;
    f.ctx.controller = &prepares;
    prepares = opens = releases = 0;
    answer = says;
    fails = failing;
    assert(open_prepared(&f, &opens, open_page, &ran) == expected);
    return ran;
}

int main(void)
{
    static const struct screen both = {.prepare = prepare, .released = released};
    static const struct screen alone = {.prepare = prepare};
    static const struct screen without = {.released = released};
    assert(!push(&both, OK, OK, OK) && prepares == 1 && opens == 1 && !releases);
    assert(!push(&both, NOT_FOUND, OK, NOT_FOUND) && prepares == 1 && !opens && !releases);
    assert(push(&both, OK, NO_MEMORY, NO_MEMORY) && opens == 1 && releases == 1);
    assert(push(&alone, OK, NO_MEMORY, NO_MEMORY) && opens == 1);
    assert(!push(&without, OK, NO_MEMORY, NO_MEMORY) && !prepares && !releases);
    return 0;
}
