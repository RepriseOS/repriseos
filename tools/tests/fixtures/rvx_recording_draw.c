/* SPDX-License-Identifier: GPL-3.0-only */
/* What an interface gets of Apple's radio and recording screens, the presets, and the row
 * the menu of a paused recording starts on. rvx_lock_draw.c has the drawing itself. */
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

static _Alignas(8) uint8_t model[RadioModel_bytes], memos[0x100], controller[0x200],
    presets[2][0x20];
static int attached, asked;
static const char *title_now, *text_now, *names[2];
static void *host_RadioModel_Get(void) { return model; }
static int host_RadioModel_IsTunerAttached(void *m) { return attached; }
static void *host_RadioPresets_GetAt(void *list, int i)
{
    assert((uint8_t *)list == model + RadioModel_presets && i < 2);
    return presets[i];
}
static void *host_RadioPresets_Find(void *list, uint32_t khz)
{
    for (int i = 0; i < 2; i++)
        if (RV_FIELD(presets[i], RadioPreset_frequency, u32) == khz)
            return presets[i];
    return NULL;
}
static char *host_NativeString_GetUtf8(struct NativeString *s)
{
    for (int i = 0; i < 2; i++)
        if ((uint8_t *)s == presets[i] + RadioPreset_name)
            return (char *)names[i];
    assert((uint8_t *)s == model + RadioModel_radio_text);
    return (char *)text_now;
}
static void *host_Volume_Get(void) { return model; }
static u32 host_method_Volume_get_method(void *v) { return 100; }
static u32 host_method_Volume_effective_ceiling_method(void *v) { return 0x100; }
static void *host_UI_FindServiceById(u32 id)
{
    static int services[2];
    assert(id == Service_Radio || id == Service_VoiceMemos);
    return services + (id == Service_VoiceMemos);
}
static const char *host_ResourceService_GetString(void *s, u32 property)
{
    if (property == Property_VoiceMemoNextName) {
        asked++;
        return "Memo 3";
    }
    assert(property == Property_RadioTitle);
    return title_now;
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

#include "../../../core/runtime/libraries/pages/radio.c"
#include "../../../core/runtime/libraries/pages/recording.c"

static int is_ready;
int rvx_ready(void) { return is_ready; }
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

static struct shown radio_state(unsigned layout)
{
    struct shown out = {0};
    page_radio_group.read(controller, radio_layouts + layout, &out);
    return out;
}

static void test_radio(void)
{
    assert(rv_interface_radio_set(NULL, "radio") == RV_OK);
    assert(set_group == &page_radio_group && set_kinds == 1 && set_all == 1);
    RV_FIELD(model, RadioModel_frequency, u32) = 98500;
    RV_FIELD(model, RadioModel_band + RadioBand_minimum, u32) = 87500;
    RV_FIELD(model, RadioModel_band + RadioBand_maximum, u32) = 107900;
    RV_FIELD(model, RadioModel_band + RadioBand_step, u32) = 200;
    title_now = "Radio";
    struct shown now = radio_state(0);
    struct rv_radio_screen *r = &now.radio;
    assert(r->state == RV_RADIO_STOPPED && !r->scanning && !r->preset); /* no tuner */
    assert(r->khz == 98500 && r->minimum == 87500 && r->maximum == 107900 && r->step == 200);
    assert(r->volume == 100 && r->volume_max == 256);
    assert(!strcmp(r->title, "Radio") && !*r->text);

    static const uint8_t views[] = {RV_RADIO_VIEW_STATION, RV_RADIO_VIEW_TUNING,
                                    RV_RADIO_VIEW_TUNING, RV_RADIO_VIEW_VOLUME};
    assert(page_radio_group.count == sizeof views);
    for (unsigned i = 0; i < sizeof views; i++)
        assert(radio_state(i).radio.view == views[i]);

    attached = 1;
    static const uint8_t states[][2] = {{RadioPlayState_Playing, RV_RADIO_PLAYING},
                                        {RadioPlayState_Paused, RV_RADIO_PAUSED},
                                        {RadioPlayState_Stopped, RV_RADIO_STOPPED},
                                        {9, RV_RADIO_STOPPED}};
    for (unsigned i = 0; i < 4; i++) {
        model[RadioModel_play_state] = states[i][0];
        assert(radio_state(0).radio.state == states[i][1]);
    }
    static const int8_t scans[] = {0, 1, -1};
    for (uint8_t i = 0; i < 3; i++) {
        controller[RadioScreenController_scan] = i;
        assert(radio_state(0).radio.scanning == scans[i]);
    }

    /* A new text at the same address is another state. */
    u32 before = radio_state(0).texts;
    assert(radio_state(0).texts == before);
    text_now = "A song";
    now = radio_state(0);
    assert(now.texts != before && !strcmp(now.radio.text, "A song"));
}

static void test_presets(void)
{
    struct rv_radio_preset preset = {.size = sizeof preset};
    assert(rv_radio_preset_get(0, NULL) == RV_BAD_ARGUMENT);
    assert(rv_radio_preset_get(0, &preset) == RV_NOT_READY);
    is_ready = 1;
    assert(rv_radio_preset_get(0, &preset) == RV_NOT_FOUND);
    RV_FIELD(model, RadioModel_presets + Array_count, u32) = 2;
    RV_FIELD(presets[0], RadioPreset_frequency, u32) = 88100;
    RV_FIELD(presets[1], RadioPreset_frequency, u32) = 98500;
    names[1] = "KEXP";
    attached = 0; /* also without a radio */
    assert(rv_radio_preset_get(0, &preset) == RV_OK);
    assert(preset.khz == 88100 && !*preset.name);
    assert(rv_radio_preset_get(1, &preset) == RV_OK);
    assert(preset.khz == 98500 && !strcmp(preset.name, "KEXP"));
    assert(rv_radio_preset_get(2, &preset) == RV_NOT_FOUND);
    assert(rv_radio_preset_get(UINT32_MAX, &preset) == RV_NOT_FOUND);
    assert(radio_state(0).radio.preset);
    preset.size--;
    assert(rv_radio_preset_get(0, &preset) == RV_BAD_ARGUMENT);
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
    test_radio();
    test_presets();
    test_recording();
    test_opened();
    puts("PASS: radio and recording screens of an interface");
    return 0;
}
