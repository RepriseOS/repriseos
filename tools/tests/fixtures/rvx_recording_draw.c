/* SPDX-License-Identifier: GPL-3.0-only */
/* What an interface gets of Apple's recording screens, and the row the menu of a paused
 * recording starts on. rvx_lock_draw.c has the drawing itself. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
/* The firmware's addresses fit 32 bits, the host's do not. */
#pragma GCC diagnostic ignored "-Wpragmas"
#pragma GCC diagnostic ignored "-Wunknown-warning-option"
#pragma GCC diagnostic ignored "-Wint-to-pointer-cast"
#pragma GCC diagnostic ignored "-Wint-to-void-pointer-cast"
#pragma GCC diagnostic ignored "-Wpointer-to-int-cast"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wvoid-pointer-to-int-cast"
#define _Static_assert(...)
#include "../../../core/apple/osos.h"
#include "../../../core/resident/patch.h"
#undef PATCH_ARM
#define PATCH_ARM
#include "../../../core/runtime/internal.h"
#include "../../../core/runtime/libraries/pages/drawn.h"
#undef _Static_assert
#undef NATIVE_CALL
#define NATIVE_CALL(name) host_##name
#undef RV_FIELD
#define FIELD_u32 uint32_t
#define FIELD_uint8_t uint8_t
#define RV_FIELD(base, offset, type)                                                   \
    (((struct __attribute__((packed)) { FIELD_##type at; } *)                          \
      ((uint8_t *)(base) + (offset)))->at)
#undef RV_METHOD
#define RV_METHOD(object, slot, type) ((type)host_method_##slot)

static _Alignas(8) uint8_t model[0x100], memos[0x100], controller[0x200];
static int asked;
static void *host_UI_FindServiceById(u32 id)
{
    static int service;
    assert(id == Service_VoiceMemos);
    return &service;
}
static const char *host_ResourceService_GetString(void *s, u32 property)
{
    assert(property == Property_VoiceMemoNextName);
    asked++;
    return "Memo 3";
}
static int no_memos;
static void *host_VoiceMemos_Get(void) { return no_memos ? NULL : memos; }
static unsigned refreshed;
static void host_VoiceMemos_RefreshElapsed(void *m) { refreshed++; }
static int picked = 2;
static void *host_UI_GetSelectionModel(void) { return model; }
static int host_method_SelectionModel_current_index_method(void *m) { return picked; }
static void *host_UI_GetLayoutManager(void) { return model; }
static void host_UI_SetScreenStateIndex(void *m, u32 index) { picked = (int)index; }

#include "../../../core/runtime/libraries/pages/recording.c"

static u32 screen_id;
u32 rvx_screen_id(void *c) { return screen_id; }
static void *top;
void *rvx_top_controller(void) { return top; }
const uint8_t *page_list_item(void *c, u32 index)
{
    static const uint8_t rows[RV_RECORDING_ROWS];
    assert(c == controller);
    return rows + index;
}
const char *page_row_text(const uint8_t *row, u32 destination)
{
    assert(destination == SourceDestination_Title);
    return "row";
}
int page_drawn_text(char *kept, u32 capacity, const char *now)
{
    now = now ? now : "";
    int changed = strcmp(kept, now) != 0;
    snprintf(kept, capacity, "%s", now);
    return changed;
}
static const struct drawn_group *set_group;
static u32 set_kinds, set_all;
int page_drawn_set(struct drawn_group *g, Pkg *p, const char *screen, u32 kinds, u32 all)
{
    set_group = g, set_kinds = kinds, set_all = all;
    return RV_OK;
}

static struct rv_recording_screen recording_state(unsigned step)
{
    struct rv_recording_screen out = {0};
    page_recording_group.read(controller, recording_layouts + step, &out);
    return out;
}

static void test_recording(void)
{
    assert(rv_interface_recording_set(NULL, "recording", 2) == RV_OK);
    assert(set_group == &page_recording_group && set_kinds == 2 &&
           set_all == RV_RECORDINGS_ALL);
    memos[VoiceMemos_elapsed_seconds] = 5;
    memos[VoiceMemos_elapsed_minutes] = 4;
    memos[VoiceMemos_elapsed_hours] = 3;
    struct rv_recording_screen now = recording_state(RV_RECORDING_STEP_RECORDING);
    assert(now.step == RV_RECORDING_STEP_RECORDING && now.seconds == 3 * 3600 + 4 * 60 + 5);
    assert(!now.paused && !now.high_quality && now.selected == -1);
    assert(!now.name && !asked); /* only a draw needs it */
    page_recording_group.complete(controller, &now);
    assert(asked == 1 && !strcmp(now.name, "Memo 3") && !now.rows[0]);

    /* A full disk pauses below the recording screen. */
    memos[VoiceMemos_paused] = 1;
    memos[VoiceMemos_quality] = VoiceMemosQuality_High;
    now = recording_state(RV_RECORDING_STEP_RECORDING);
    assert(now.step == RV_RECORDING_STEP_RECORDING && now.paused && now.high_quality);

    now = recording_state(RV_RECORDING_STEP_PAUSED);
    assert(now.step == RV_RECORDING_STEP_PAUSED && now.paused && now.selected == 2);
    page_recording_group.complete(controller, &now);
    for (int i = 0; i < RV_RECORDING_ROWS; i++)
        assert(!strcmp(now.rows[i], "row"));

    no_memos = 1;
    now = recording_state(RV_RECORDING_STEP_RECORDING);
    assert(!now.seconds && now.selected == -1);
    no_memos = 0;
}

/* The menu of a paused recording starts on Resume, never on the Delete of the last one. */
static void test_opened(void)
{
    screen_id = RES_VoiceMemos_Context_Menu_Screen;
    page_recording_opened(controller); /* it did not open */
    assert(picked == 2 && !refreshed);
    top = controller;
    screen_id = RES_VoiceMemos_Screen;
    page_recording_opened(controller);
    assert(picked == 2 && !refreshed);
    screen_id = RES_VoiceMemos_Context_Menu_Screen;
    page_recording_opened(controller);
    assert(!picked && refreshed == 1);
}

int main(void)
{
    test_recording();
    test_opened();
    puts("PASS: recording screens of an interface");
    return 0;
}
