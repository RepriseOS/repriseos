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
uint8_t page_opening;
static int microphone = 1, toggles, saved, deleted, started, disk_full;
static u32 popped_to;
static uint8_t backlight = !BacklightState_Off;
#undef ADDR_Backlight_state
#define ADDR_Backlight_state (&backlight)
static int host_VoiceMemos_HasMicrophone(void *m) { return microphone; }
static void host_VoiceMemos_ToggleRecording(void *m)
{
    toggles++;
    if (microphone)
        memos[VoiceMemos_paused] ^= 1;
}
static void over(void *m)
{
    memos[VoiceMemos_recording] = memos[VoiceMemos_paused] = memos[VoiceMemos_prepared] = 0;
}
static void host_VoiceMemos_FinishRecording(void *m, int last) { saved += last, over(m); }
static uint8_t recorder[0x100];
static void *host_Recorder_Get(void) { return recorder; }
static void host_VoiceMemos_DiscardRecording(void *m)
{
    recorder[Recorder_release_buffer] = 1;
    deleted++, over(m);
}
static u32 screen_id;
static void host_Navigator_PopToScreen(u32 screen, u32 history, u32 skip)
{
    assert(history == 1 && !skip && !memos[VoiceMemos_recording]);
    popped_to = screen_id = screen;
}
static void host_VoiceMemosMainMenu_StartRecording(void *c)
{
    assert(c == controller && screen_id == RES_VoiceMemos_Main_Menu_Screen);
    assert(page_opening);
    started++;
    if (disk_full)
        return;
    memos[VoiceMemos_recording] = 1;
    screen_id = RES_VoiceMemos_Screen;
}
static int own(void *c, void *event) { return 5; }
static uint8_t navigator[0x40];
static void *host_Navigator_Get(void) { return navigator; }
static int menus, pushed_menus, no_menu;
#define osos_controller_registry() NULL
#define osos_create_screen_controller host_create
#define osos_controller_push host_push
#define osos_button_ui_key(e) RV_FIELD(e, 0x20, u32)
static void *host_create(void *registry, u32 screen, u32 layout, u32 transition)
{
    assert(screen == RES_VoiceMemos_Context_Menu_Screen);
    assert(layout == RES_VoiceMemos_Menu_Screen_Paused_Layout);
    menus++;
    return no_menu ? NULL : navigator;
}
static void host_push(void *above, void *c)
{
    assert(above == controller && c == navigator);
    pushed_menus++;
}
static int (*events)(void *, void *) = own;
#undef SITE_VoiceMemosController_HandleEvent_slot
#define SITE_VoiceMemosController_HandleEvent_slot (&events)

#include "../../../core/runtime/libraries/pages/recording.c"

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
struct frame *rvx_drawing;
static Pkg interface, other;
const Pkg *page_interface(void) { return &interface; }
static int takes;
int page_drawn_input(struct drawn_group *g, void *c, void *event)
{
    assert(g == &page_recording_group && c == controller);
    return takes;
}
static int may_open = RV_OK;
int page_may_open(void) { return rvx_drawing ? RV_BAD_CONTEXT : may_open; }
static int list_open, list_result, slides_in;
int page_on_stack(u32 screen)
{
    if (screen == RES_VoiceMemos_Screen)
        return slides_in;
    assert(screen == RES_VoiceMemos_Main_Menu_Screen);
    return list_open;
}
int page_choose_stock(u32 item)
{
    assert(item == RES_MainMenu_VoiceMemos_Item && !list_open);
    if (list_result == RV_OK)
        list_open = 1, screen_id = RES_VoiceMemos_Main_Menu_Screen;
    return list_result;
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

/* The canvas gets each event first. */
static void test_input(void)
{
    assert(events == hear && own_handler == own);
    assert(rv_interface_recording_set((void *)&interface, "recording", 1) == RV_OK);
    assert(events == hear && own_handler == own);
    static const struct screen skin;
    static uint8_t event[0x40];
    RV_FIELD(event, InputEvent_kind, u32) = InputEvent_ButtonUp;
    RV_FIELD(event, 0x20, u32) = UIKey_Menu;
    page_recording_group.skin = &skin;
    top = controller;
    memos[VoiceMemos_recording] = 1, memos[VoiceMemos_paused] = 0;
    assert(events(controller, event) == 5 && !menus);
    /* Menu and Play open the menu of a paused recording and do not continue it. */
    memos[VoiceMemos_paused] = 1;
    assert(events(controller, event) == 1 && pushed_menus == 1 && !toggles);
    RV_FIELD(event, 0x20, u32) = UIKey_Play;
    assert(events(controller, event) == 1 && pushed_menus == 2);
    no_menu = 1;
    assert(events(controller, event) == 1 && menus == 3 && pushed_menus == 2);
    RV_FIELD(event, 0x20, u32) = UIKey_Next;
    assert(events(controller, event) == 5);
    RV_FIELD(event, 0x20, u32) = UIKey_Menu;
    RV_FIELD(event, InputEvent_kind, u32) = InputEvent_ButtonPressAndHold;
    assert(events(controller, event) == 5);
    RV_FIELD(event, InputEvent_kind, u32) = InputEvent_ButtonUp;
    takes = 1;
    assert(events(controller, event) == 1 && menus == 3);
    takes = 0;
    page_recording_group.skin = NULL; /* given back during the pause */
    assert(events(controller, event) == 1 && menus == 4);
    page_recording_group.skin = &skin;
    over(memos);
}

static void test_control(void)
{
    rv_extension_handle self = (void *)&interface;
    static struct frame drawing;
    top = controller;
    screen_id = 1;
    memos[VoiceMemos_paused] = 0;
    assert(rv_recording_start((void *)&other) == RV_NOT_FOUND);
    assert(rv_recording_start(NULL) == RV_NOT_FOUND);
    rvx_drawing = &drawing;
    assert(rv_recording_start(self) == RV_BAD_CONTEXT);
    assert(rv_recording_save(self) == RV_BAD_CONTEXT);
    rvx_drawing = NULL;
    assert(rv_recording_pause(self, 1) == RV_NOT_FOUND);
    assert(rv_recording_delete(self) == RV_NOT_FOUND);
    may_open = RV_NOT_READY;
    assert(rv_recording_start(self) == RV_NOT_READY);
    may_open = RV_OK;
    navigator[Navigator_popping] = 1;
    assert(rv_recording_start(self) == RV_NOT_READY);
    navigator[Navigator_popping] = 0;
    memos[VoiceMemos_prepared] = 1;
    slides_in = 1;
    assert(rv_recording_start(self) == RV_CONFLICT && !deleted);
    slides_in = 0;
    microphone = 0;
    assert(rv_recording_start(self) == RV_NOT_FOUND);
    microphone = 1;
    backlight = BacklightState_Off;
    assert(rv_recording_start(self) == RV_CONFLICT);
    backlight = !BacklightState_Off;
    list_result = RV_NO_MEMORY;
    assert(rv_recording_start(self) == RV_NO_MEMORY && !started);
    /* One that never began is over. */
    assert(deleted == 1 && !memos[VoiceMemos_prepared]);
    assert(!recorder[Recorder_release_buffer]);
    deleted = 0;
    list_result = RV_OK;
    disk_full = 1;
    assert(rv_recording_start(self) == RV_NO_MEMORY && started == 1);
    disk_full = 0;
    assert(rv_recording_start(self) == RV_OK && started == 2);
    assert(rv_recording_start(self) == RV_CONFLICT && started == 2);

    assert(rv_recording_pause((void *)&other, 1) == RV_NOT_FOUND);
    page_recording_group.kinds = RV_RECORDINGS_ALL;
    assert(rv_recording_pause(self, 0) == RV_OK && !toggles);
    const struct screen *skin = page_recording_group.skin;
    page_recording_group.skin = NULL;
    assert(rv_recording_pause(self, 1) == RV_NOT_FOUND && !toggles);
    page_recording_group.skin = skin;
    page_recording_group.kinds = RV_RECORDING_BIT(RV_RECORDING_STEP_PAUSED);
    assert(rv_recording_pause(self, 1) == RV_NOT_FOUND && !toggles);
    page_recording_group.kinds = RV_RECORDINGS_ALL;
    refreshed = 0;
    assert(rv_recording_pause(self, 7) == RV_OK && toggles == 1 && refreshed == 1);
    assert(rv_recording_pause(self, 1) == RV_OK && toggles == 1);
    microphone = 0;
    assert(rv_recording_pause(self, 0) == RV_CONFLICT);
    microphone = 1;
    assert(rv_recording_pause(self, 0) == RV_OK && !memos[VoiceMemos_paused]);
    screen_id = 1; /* another screen is above it */
    assert(rv_recording_save(self) == RV_NOT_FOUND);
    screen_id = RES_VoiceMemos_Context_Menu_Screen;
    assert(rv_recording_save(self) == RV_NOT_FOUND);
    assert(rv_recording_pause(self, 0) == RV_NOT_FOUND);
    screen_id = RES_VoiceMemos_Screen;
    assert(rv_recording_save(self) == RV_OK && saved == 1 && !deleted);
    assert(popped_to == RES_VoiceMemos_Main_Menu_Screen);
    assert(rv_recording_save(self) == RV_NOT_FOUND);
    assert(rv_recording_start(self) == RV_OK);
    assert(rv_recording_delete(self) == RV_OK && saved == 1 && deleted == 1);
}

int main(void)
{
    test_recording();
    test_opened();
    test_input();
    test_control();
    puts("PASS: recording screens of an interface");
    return 0;
}
