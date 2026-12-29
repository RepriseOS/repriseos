/* SPDX-License-Identifier: GPL-3.0-only */
/* What the action and the screen of a row get of its `data`. */
#include <assert.h>
#include <stdlib.h>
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
#include "../../../core/runtime/ui/actions.c"

static const char tenth[] = "tenth";
static void *opened_with;
static const void *acted_with;
int rvx_open(Pkg *p, const char *id, void *arg, void *controller)
{
    (void)p, (void)id, (void)controller;
    opened_with = arg;
    return OK;
}

/* What the rest of actions.c calls. */
const struct rvx_setting *rvx_declaration(Pkg *p, uint16_t k) { (void)p, (void)k; abort(); }
struct frame *rvx_new_frame(Pkg *p, void *arg) { (void)p, (void)arg; abort(); }
int rvx_present(struct frame *f, void *parent) { (void)f, (void)parent; abort(); }
int rvx_set_int(Pkg *p, uint16_t k, int32_t v) { (void)p, (void)k, (void)v; abort(); }
int32_t rvx_shown_value(Pkg *p, uint16_t k) { (void)p, (void)k; abort(); }
void *rvx_top_controller(void) { abort(); }
u32 rvx_positions(const struct rvx_setting *s) { (void)s; abort(); }
int rvx_value_shown(Pkg *p, const struct rvx_setting *s, int32_t v) { (void)p, (void)s, (void)v; abort(); }
int rvx_write_setting(Pkg *p, uint16_t k, uint8_t t, const void *v, u32 n)
{
    (void)p, (void)k, (void)t, (void)v, (void)n;
    abort();
}

static void act(const struct context *ctx) { acted_with = ctx->data; }

int main(void)
{
    struct context ctx = {0};
    struct row row = {.kind = RV_ROW_KIND_ACTION, .action = act, .data = tenth};
    assert(rvx_act(&ctx, &row, NULL) == OK && acted_with == tenth && !ctx.data);
    row = (struct row){.kind = RV_ROW_KIND_PUSH, .screen = "page", .data = tenth};
    assert(rvx_act(&ctx, &row, NULL) == OK && opened_with == tenth);
    row.data = NULL;
    assert(rvx_act(&ctx, &row, NULL) == OK && !opened_with);
    return 0;
}
