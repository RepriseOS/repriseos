/* SPDX-License-Identifier: GPL-3.0-only */
/* The radio for extensions: what it tells, the end of a seek with and without a station,
 * a scan, the presets, and a radio that is unplugged. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
/* The firmware's addresses fit 32 bits, the host's do not. */
#pragma GCC diagnostic ignored "-Wpragmas"
#pragma GCC diagnostic ignored "-Wunknown-warning-option"
#pragma GCC diagnostic ignored "-Wint-to-pointer-cast"
#pragma GCC diagnostic ignored "-Wpointer-to-int-cast"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#define _Static_assert(...)
#include "../../../core/apple/osos.h"
#include "../../../core/resident/patch.h"
#undef PATCH_ARM
#define PATCH_ARM
#include "../../../core/runtime/internal.h"
#include "../../../core/runtime/services/ui_timer.h"
#include "../../../core/runtime/ui/screen.h"
#undef _Static_assert
#undef NATIVE_CALL
#define NATIVE_CALL(name) host_##name
/* u32 holds a pointer of the host below, a field stays 32 bits wide. */
#undef RV_FIELD
#define FIELD_u32 uint32_t
#define FIELD_uint8_t uint8_t
#define FIELD_volatile volatile
#define FIELD_void void
#define RV_FIELD(base, offset, type)                                                   \
    (((struct __attribute__((packed)) { FIELD_##type at; } *)                          \
      ((uint8_t *)(base) + (offset)))->at)
#undef RV_METHOD
#define RV_METHOD(object, offset, type) ((type)method_##offset)

enum { STATIONS = 8 };

static _Alignas(8) uint8_t model[RadioModel_bytes + 8], service[0x80], device[0x80],
    memos[0x100];
static void *instance = model;
#undef ADDR_RadioModel_instance
#define ADDR_RadioModel_instance (&instance)

static int tuner_attached, starts, stops, pauses, seeks_up, seeks_down, tuned, fed;
static struct station {
    uint8_t bytes[RadioPreset_bytes];
} *entries[STATIONS];
static unsigned count;

static void attached_is(int on) { tuner_attached = on; }
static void *host_RadioModel_Get(void) { return model; }
static int host_RadioModel_IsTunerAttached(void *m) { return tuner_attached; }
static uint32_t frequency(void) { return RV_FIELD(model, RadioModel_frequency, u32); }
static void host_RadioModel_SetFrequency(void *m, uint32_t khz, int force)
{
    tuned++;
    RV_FIELD(model, RadioModel_frequency, u32) = khz;
}
static void state_is(uint8_t state) { model[RadioModel_play_state] = state; }
static void host_RadioModel_Start(void *m) { starts++, state_is(RadioPlayState_Playing); }
static void host_RadioModel_Pause(void *m) { pauses++, state_is(RadioPlayState_Paused); }
static void host_RadioModel_Stop(void *m) { stops++, state_is(RadioPlayState_Stopped); }
static void host_RadioModel_SeekUp(void *m) { seeks_up++, device[RadioTuner_seeking] = 1; }
static void host_RadioModel_SeekDown(void *m)
{
    seeks_down++, device[RadioTuner_seeking] = 1;
}
static void host_RadioModel_NextPreset(void *m) { host_RadioModel_SetFrequency(m, 1, 0); }
static void host_RadioModel_PreviousPreset(void *m)
{
    host_RadioModel_SetFrequency(m, 2, 0);
}
static void *host_RadioTuner_Get(void)
{
    void *d = device;
    memcpy(service + RadioTunerService_device, &d, sizeof d);
    return service;
}
static void *host_RadioPresets_GetAt(void *list, int i)
{
    assert((unsigned)i < count);
    return entries[i];
}
static void *host_RadioPresets_Find(void *list, uint32_t khz)
{
    for (unsigned i = 0; i < count; i++)
        if (RV_FIELD(entries[i], RadioPreset_frequency, u32) == khz)
            return entries[i];
    return NULL;
}
static void count_is(unsigned n)
{
    count = n;
    RV_FIELD(model, RadioModel_presets + Array_count, u32) = n;
}
static int host_RadioPresets_Remove(void *list, void *preset)
{
    for (unsigned i = 0; i < count; i++)
        if (entries[i] == preset) {
            free(preset);
            memmove(entries + i, entries + i + 1, (count - i - 1) * sizeof *entries);
            count_is(count - 1);
            return (int)i;
        }
    assert(!"a preset of the list");
    return -1;
}
/* The stations of the region, as Apple writes them to the file. */
static uint32_t stations[STATIONS];
static int notified, toggled;
static void host_RadioStations_Set(void *list, uint32_t khz, int on)
{
    assert(list == stations);
    for (unsigned i = 0; i < STATIONS; i++)
        if (stations[i] == (on ? 0 : khz)) {
            stations[i] = on ? khz : 0;
            return;
        }
    assert(!"room for the station, or the station");
}
static void *host_Runtime_OperatorNew(uint32_t bytes) { return calloc(1, bytes); }
static void *host_RadioPreset_Init(void *preset, uint32_t khz, const char *name)
{
    assert(!*name);
    RV_FIELD(preset, RadioPreset_frequency, u32) = khz;
    return preset;
}
static void *method_RadioTunerService_get_stations_method(void *s)
{
    assert(s == service);
    return stations;
}
static void method_Array_append_method(void *list, void **preset)
{
    assert(list == model + RadioModel_presets && count < STATIONS);
    unsigned i = count;
    for (; i && RV_FIELD(entries[i - 1], RadioPreset_frequency, u32) >
                    RV_FIELD(*preset, RadioPreset_frequency, u32); i--)
        entries[i] = entries[i - 1];
    entries[i] = *preset;
    count_is(count + 1);
}
static void method_Model_notify_method(void *m, uint32_t type, uint32_t property)
{
    assert(m == model && type == Notify_All && property == Property_RadioTitle);
    notified++;
}
static void host_RadioModel_TogglePreset(void *m) { toggled++; }
static void *host_VoiceMemos_Get(void) { return memos; }
static char *host_NativeString_GetUtf8(struct NativeString *s)
{
    return (uint8_t *)s == model + RadioModel_radio_text ? "A song" : NULL;
}

#define rvx_hook host_hook
#define rvx_bind_core host_bind
#define rvx_next host_next
#define section(name) unused
#define u32 uintptr_t
struct host_hook {
    uint32_t site;
    u32 value;
    int priority, mode, flags;
};
static int host_bind(const struct host_hook *h) { return RV_OK; }
static u32 host_next(const void *n, u32 a, u32 b, u32 c, u32 d, u32 e, u32 f) { return 7; }
const struct rvx_library_export rvx_library_exports[1];
#include "../../../core/runtime/libraries/radio/radio.c"
#undef u32
#undef section

static int is_ready;
int rvx_ready(void) { return is_ready; }
struct frame *rvx_drawing;
void rvx_event_feed(uint32_t event, uint32_t value)
{
    assert(event == RV_EVENT_RADIO);
    fed++;
}
static void (*posted)(void);
void rvx_post_core(enum rvx_core_post place, void (*call)(void))
{
    assert(place == (call == plugged ? RVX_CORE_POST_RADIO_PLUG : RVX_CORE_POST_RADIO));
    posted = call;
}
/* The events a call of Apple's radio code causes when the radio comes or goes. */
static int plug(int on)
{
    int before = fed;
    attached_is(on);
    on_rows(NULL);
    posted();
    return fed - before;
}
static uint32_t runs;
void rvx_ui_timer_start(struct rvx_ui_timer *t, uint32_t ms) { runs = ms; }
void rvx_ui_timer_stop(struct rvx_ui_timer *t) { runs = 0; }

static void pass(uint32_t ms)
{
    while (runs && ms >= runs) {
        ms -= runs;
        runs = 0;
        timer.fired(&timer);
    }
}

/* The tuner answers: a station at `khz`, 0 for none. */
static void answer(uint32_t khz)
{
    if (!khz)
        return;
    device[RadioTuner_seeking] = 0;
    RV_FIELD(model, RadioModel_frequency, u32) = khz;
    on_notify(model, 0, 0, NULL);
    posted();
}

static struct rv_radio now(void)
{
    struct rv_radio r = {.size = sizeof r};
    assert(rv_radio_get(&r) == RV_OK);
    return r;
}

static void test_state(void)
{
    struct rv_radio r = {.size = sizeof r};
    assert(rv_radio_get(NULL) == RV_BAD_ARGUMENT);
    assert(rv_radio_get(&r) == RV_NOT_READY && rv_radio_play(NULL) == RV_NOT_READY);
    is_ready = 1;
    assert(rv_radio_get(&r) == RV_NOT_FOUND && rv_radio_play(NULL) == RV_NOT_FOUND);
    r.size--;
    assert(rv_radio_get(&r) == RV_BAD_ARGUMENT);
    tuner_attached = 1;
    state_is(RadioPlayState_Stopped);
    RV_FIELD(model, RadioModel_frequency, u32) = 98500;
    RV_FIELD(model, RadioModel_band + RadioBand_minimum, u32) = 87500;
    RV_FIELD(model, RadioModel_band + RadioBand_maximum, u32) = 107900;
    RV_FIELD(model, RadioModel_band + RadioBand_step, u32) = 200;
    r = now();
    assert(r.state == RV_RADIO_STATE_STOPPED && !r.preset && !r.seeking && !r.scanning);
    assert(r.khz == 98500 && r.minimum == 87500 && r.maximum == 107900 && r.step == 200);
    assert(!*r.name && !strcmp(r.text, "A song"));

    memos[VoiceMemos_recording] = 1;
    assert(rv_radio_play(NULL) == RV_CONFLICT && !starts);
    memos[VoiceMemos_recording] = 0;
    assert(rv_radio_seek(NULL, 1) == RV_CONFLICT && !seeks_up);
    assert(rv_radio_play(NULL) == RV_OK && rv_radio_play(NULL) == RV_OK && starts == 1);
    assert(now().state == RV_RADIO_STATE_PLAYING);
    assert(rv_radio_pause(NULL) == RV_OK && rv_radio_pause(NULL) == RV_OK && pauses == 1);
    assert(now().state == RV_RADIO_STATE_PAUSED);
    assert(rv_radio_stop(NULL) == RV_OK && stops == 1);

    static struct frame drawing;
    rvx_drawing = &drawing;
    assert(rv_radio_play(NULL) == RV_BAD_CONTEXT && now().khz == 98500);
    rvx_drawing = NULL;
}

static void test_tune(void)
{
    assert(rv_radio_tune(NULL, 87499) == RV_BAD_ARGUMENT);
    assert(rv_radio_tune(NULL, 107901) == RV_BAD_ARGUMENT && !tuned);
    assert(rv_radio_tune(NULL, 98500) == RV_OK && !tuned);
    assert(rv_radio_tune(NULL, 98650) == RV_OK && frequency() == 98700);
    assert(rv_radio_tune(NULL, 107900) == RV_OK && frequency() == 107900);
    /* A region that does not end on a step. */
    RV_FIELD(model, RadioModel_band + RadioBand_maximum, u32) = 107850;
    assert(rv_radio_tune(NULL, 107850) == RV_OK && frequency() == 107700);
    RV_FIELD(model, RadioModel_band + RadioBand_maximum, u32) = 107900;
}

static void test_seek(void)
{
    rv_radio_play(NULL);
    assert(rv_radio_seek(NULL, 0) == RV_BAD_ARGUMENT);
    assert(rv_radio_seek(NULL, -5) == RV_OK && seeks_down == 1);
    assert(now().seeking == -1 && !now().scanning);
    pass(1000);
    assert(now().seeking == -1);
    int before = fed;
    answer(92100);
    assert(!now().seeking && now().khz == 92100 && fed > before && !runs);

    /* No station, and the tuner says so by its byte alone. */
    rv_radio_seek(NULL, 1);
    device[RadioTuner_seeking] = 0;
    before = fed;
    pass(LOOK_MS);
    assert(!now().seeking && fed == before + 1 && !runs);
    /* It never answers. */
    rv_radio_seek(NULL, 1);
    pass(SEEK_MAX_MS - LOOK_MS);
    assert(now().seeking == 1);
    pass(LOOK_MS);
    assert(!now().seeking && !runs);
}

static void test_scan(void)
{
    seeks_up = 0;
    assert(rv_radio_scan(NULL, 1) == RV_OK && seeks_up == 1);
    assert(now().scanning == 1 && now().seeking == 1);
    pass(500);
    answer(93300);
    assert(now().scanning == 1 && !now().seeking);
    pass(SCAN_MS - LOOK_MS);
    assert(seeks_up == 1);
    pass(LOOK_MS);
    assert(seeks_up == 2 && now().seeking == 1);
    /* The next station plays as long after a seek that took its time. */
    pass(5000);
    answer(94100);
    pass(SCAN_MS - LOOK_MS);
    assert(seeks_up == 2 && !now().seeking);
    pass(LOOK_MS);
    assert(seeks_up == 3);
    answer(95100);
    /* The tuner answers an earlier call first, the station comes after it. */
    pass(SCAN_MS);
    assert(seeks_up == 4 && now().seeking);
    answer(frequency());
    pass(2000);
    answer(95700);
    pass(SCAN_MS - LOOK_MS);
    assert(seeks_up == 4);
    pass(LOOK_MS);
    assert(seeks_up == 5);
    answer(95900);
    /* Any other call ends it. */
    assert(rv_radio_tune(NULL, 98500) == RV_OK && !now().scanning && !runs);
    rv_radio_scan(NULL, -1);
    assert(now().scanning == -1);
    assert(rv_radio_scan(NULL, 0) == RV_OK && !now().scanning && !runs);
    /* A song that starts stops the radio. */
    rv_radio_scan(NULL, 1);
    state_is(RadioPlayState_Stopped);
    on_notify(model, 0, 0, NULL);
    posted();
    assert(!now().scanning && !runs);
    /* The radio is unplugged. */
    rv_radio_play(NULL);
    rv_radio_scan(NULL, 1);
    tuner_attached = 0;
    int before = fed;
    pass(LOOK_MS);
    assert(!runs && fed > before);
    tuner_attached = 1;
    assert(!now().scanning && !now().seeking);
    /* The same between two seeks. */
    rv_radio_scan(NULL, 1);
    answer(96100);
    tuner_attached = 0;
    before = fed;
    pass(LOOK_MS);
    assert(!runs && fed == before + 1);
    tuner_attached = 1;
    /* The end of a scan is told also when nothing else changes. */
    rv_radio_scan(NULL, 1);
    answer(96100);
    before = fed;
    assert(rv_radio_play(NULL) == RV_OK && fed == before + 1);
    assert(rv_radio_play(NULL) == RV_OK && fed == before + 1);
    rv_radio_scan(NULL, 1);
    before = fed;
    assert(rv_radio_tune(NULL, 1) == RV_BAD_ARGUMENT && fed == before + 1);
    /* Apple's model tells of no radio that comes or goes. */
    state_is(RadioPlayState_Stopped);
    plug(1);
    assert(plug(0) == 1 && !plug(0) && plug(1) == 1 && !plug(1));
    /* Out and in again before the core looks. */
    state_is(RadioPlayState_Playing);
    plug(1);
    state_is(RadioPlayState_Stopped);
    assert(plug(1) == 1 && !plug(1));
    rv_radio_play(NULL);
    /* Another model of Apple's. */
    posted = NULL;
    on_notify(memos, 0, 0, NULL);
    assert(!posted);
}

static uint32_t preset_at(uint32_t index)
{
    struct rv_radio_preset p = {.size = sizeof p};
    int result = rv_radio_preset_get(index, &p);
    assert(result == RV_OK || result == RV_NOT_FOUND);
    if (result != RV_OK)
        return 0;
    assert(!*p.name);
    return p.khz;
}

static void test_presets(void)
{
    void *s = service;
    struct rv_radio_preset p = {.size = 1};
    memcpy(model + RadioModel_tuner, &s, sizeof s);
    assert(rv_radio_preset_get(0, NULL) == RV_BAD_ARGUMENT);
    assert(rv_radio_preset_get(0, &p) == RV_BAD_ARGUMENT && !preset_at(0));
    assert(rv_radio_preset_step(NULL, 1) == RV_NOT_FOUND);
    assert(rv_radio_preset_step(NULL, 0) == RV_BAD_ARGUMENT);
    rv_radio_tune(NULL, 98500);

    assert(rv_radio_preset_set(NULL, 87499, 1) == RV_BAD_ARGUMENT);
    assert(rv_radio_preset_set(NULL, 101100, 0) == RV_OK && !notified);
    assert(rv_radio_preset_set(NULL, 101150, 1) == RV_OK && notified == 1);
    assert(preset_at(0) == 101100 || preset_at(0) == 101300);
    uint32_t high = preset_at(0);
    assert(stations[0] == high && model[RadioModel_presets_changed] == 1);
    assert(rv_radio_preset_set(NULL, high, 1) == RV_OK && notified == 1 && count == 1);
    assert(rv_radio_preset_set(NULL, 90100, 5) == RV_OK && count == 2);
    assert(preset_at(0) == 90100 && preset_at(1) == high && !preset_at(2));
    assert(!now().preset && frequency() == 98500);

    /* Apple's button does it for the tuned frequency. */
    assert(rv_radio_preset_set(NULL, 98500, 1) == RV_OK && toggled == 1 && count == 2);
    assert(rv_radio_preset_set(NULL, 98500, 0) == RV_OK && toggled == 1);

    /* Presets are read without a radio, and changed with one. */
    tuner_attached = 0;
    assert(preset_at(1) == high);
    assert(rv_radio_preset_set(NULL, high, 0) == RV_NOT_FOUND && count == 2);
    tuner_attached = 1;
    rv_radio_play(NULL);
    rv_radio_scan(NULL, 1);
    model[RadioModel_presets_changed] = 0;
    assert(rv_radio_preset_set(NULL, high, 0) == RV_OK && !now().scanning);
    assert(count == 1 && !stations[0] && model[RadioModel_presets_changed] == 1);

    assert(rv_radio_preset_step(NULL, 9) == RV_OK && frequency() == 1);
    assert(rv_radio_preset_step(NULL, -9) == RV_OK && frequency() == 2);
    rv_radio_tune(NULL, 90100);
    assert(now().preset);
    assert(rv_radio_preset_set(NULL, 90100, 0) == RV_OK && toggled == 2);
    free(entries[0]);
    count_is(0);
}

int main(void)
{
    test_state();
    test_tune();
    test_seek();
    test_scan();
    test_presets();
    puts("PASS: the radio");
    return 0;
}
