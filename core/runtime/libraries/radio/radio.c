/* SPDX-License-Identifier: GPL-3.0-only */

/* The FM radio for extensions (rv_radio_*), over Apple's model of it.
 *
 * Apple's radio screen makes a scan of single seeks, and so does this library. The model
 * tells of a station a seek found. Nothing tells of a seek without one, so it ends after
 * a time. */

#include "runtime/internal.h"
#include "runtime/hooks/core_sites.h"
#include "runtime/services/ui_timer.h"
#include "runtime/ui/screen.h"
#include "osos.h"
#include "osos-2.0.5.h"
#include "rv_api.h"
#include "rv_events.h"
#include "rv_radio.h"

enum {
    LOOK_MS = 250,
    SEEK_MAX_MS = 15000,
    SCAN_MS = 3000, /* on each station */
};

static struct {
    int8_t direction; /* of the scan, and of the seek while one runs */
    uint8_t seeking, scanning;
    uint32_t elapsed_ms; /* since the seek began or ended */
    uint32_t khz;        /* the station of a scan */
} search;

static uint8_t bound;
static uint8_t known; /* standing() of the last event */

static void *model_get(void)
{
    return NATIVE_CALL(RadioModel_Get)();
}

/* The model with a radio connected, else NULL. Its state byte tells of a radio that plays
 * also without one. */
static void *connected(void)
{
    void *model = model_get();
    return model && NATIVE_CALL(RadioModel_IsTunerAttached)(model) ? model : NULL;
}

static uint8_t play_state(void *model)
{
    switch (RV_FIELD(model, RadioModel_play_state, uint8_t)) {
    case RadioPlayState_Playing:
        return RV_RADIO_STATE_PLAYING;
    case RadioPlayState_Paused:
        return RV_RADIO_STATE_PAUSED;
    default:
        return RV_RADIO_STATE_STOPPED;
    }
}

/* 0 without a radio, else its state and 1. */
static uint8_t standing(void)
{
    void *model = connected();
    return model ? play_state(model) + 1 : 0;
}

static void *presets_of(void *model)
{
    return (uint8_t *)model + RadioModel_presets;
}

static void tell(void)
{
    rvx_event_feed(RV_EVENT_RADIO, 0);
}

/* 1 until the tuner has a new frequency, also after a seek without a station. */
static int tuner_seeks(void)
{
    void *service = NATIVE_CALL(RadioTuner_Get)();
    void *device = service ? RV_FIELD(service, RadioTunerService_device, void *) : NULL;
    return device && RV_FIELD(device, RadioTuner_seeking, volatile uint8_t);
}

static void look(struct rvx_ui_timer *timer);
static struct rvx_ui_timer timer = {.fired = look};

static void stop_search(void)
{
    search.direction = 0;
    search.seeking = search.scanning = 0;
    rvx_ui_timer_stop(&timer);
}

static void seek(void *model)
{
    search.seeking = 1;
    search.elapsed_ms = 0;
    search.khz = RV_FIELD(model, RadioModel_frequency, u32);
    if (search.direction > 0)
        NATIVE_CALL(RadioModel_SeekUp)(model);
    else
        NATIVE_CALL(RadioModel_SeekDown)(model);
    rvx_ui_timer_start(&timer, LOOK_MS);
}

/* Ends a seek that is over. */
static void settle(void)
{
    if (!search.seeking || (tuner_seeks() && search.elapsed_ms < SEEK_MAX_MS))
        return;
    search.seeking = 0;
    search.elapsed_ms = 0;
    if (!search.scanning)
        stop_search();
}

static void look(struct rvx_ui_timer *self)
{
    void *model = connected();
    if (!search.direction)
        return;
    uint8_t seeking = search.seeking, scanning = search.scanning;
    search.elapsed_ms += LOOK_MS;
    if (!model || play_state(model) != RV_RADIO_STATE_PLAYING)
        stop_search();
    else
        settle();
    if (search.scanning && !search.seeking && search.elapsed_ms >= SCAN_MS)
        seek(model);
    else if (search.direction)
        rvx_ui_timer_start(self, LOOK_MS);
    if (search.seeking != seeking || search.scanning != scanning)
        tell();
}

/* Something of the radio changed. */
static void changed(void)
{
    void *model = connected();
    if (search.direction && (!model || play_state(model) != RV_RADIO_STATE_PLAYING))
        stop_search();
    settle();
    /* The answer to an earlier call can end the seek before its station comes. */
    if (search.scanning && RV_FIELD(model, RadioModel_frequency, u32) != search.khz) {
        search.khz = RV_FIELD(model, RadioModel_frequency, u32);
        search.elapsed_ms = 0;
    }
    known = standing();
    tell();
}

static u32 on_notify(void *model, u32 type, u32 property, const void *next)
{
    u32 result = rvx_next(next, (u32)model, type, property, 0, 0, 0);
    if (model == *(void **)ADDR_RadioModel_instance)
        rvx_post_core(RVX_CORE_POST_RADIO, changed);
    return result;
}

static void plugged(void)
{
    /* A radio that was away for a moment has stopped. */
    if (standing() != known)
        changed();
}

/* Apple's model is silent about a radio that comes or goes. Its rows in Settings follow. */
static u32 on_rows(const void *next)
{
    u32 result = rvx_next(next, 0, 0, 0, 0, 0, 0);
    rvx_post_core(RVX_CORE_POST_RADIO_PLUG, plugged);
    return result;
}

static const struct rvx_hook hooks[] = {
    {RV_CORE_SITE_Model_Notify_entry, (u32)on_notify, 0, RV_HOOK_MODE_FILTER, 0},
    {RV_CORE_SITE_Settings_UpdateRadioItems_entry, (u32)on_rows, 0, RV_HOOK_MODE_FILTER, 0},
};
enum { HOOKS = sizeof hooks / sizeof *hooks };

static void watch(void)
{
    if (bound == HOOKS || rvx_drawing)
        return;
    known = standing();
    while (bound < HOOKS && rvx_bind_core(hooks + bound) == RV_OK)
        bound++;
}

/* The model for a call that changes the radio. It ends a scan. */
static int control(void **model)
{
    if (rvx_drawing)
        return RV_BAD_CONTEXT;
    if (!rvx_ready())
        return RV_NOT_READY;
    watch();
    if (search.direction)
        tell();
    stop_search();
    *model = connected();
    return *model ? RV_OK : RV_NOT_FOUND;
}

static const char *utf8(const void *string)
{
    const char *text =
        NATIVE_CALL(NativeString_GetUtf8)((struct NativeString *)(uintptr_t)string);
    return text ? text : "";
}

int rv_radio_get(struct rv_radio *out)
{
    if (!out || out->size != sizeof *out)
        return RV_BAD_ARGUMENT;
    if (!rvx_ready())
        return RV_NOT_READY;
    watch();
    void *model = connected();
    if (!model)
        return RV_NOT_FOUND;
    const uint8_t *band = (const uint8_t *)model + RadioModel_band;
    const uint8_t *preset;
    out->state = play_state(model);
    out->khz = RV_FIELD(model, RadioModel_frequency, u32);
    preset = NATIVE_CALL(RadioPresets_Find)(presets_of(model), out->khz);
    out->preset = preset != NULL;
    out->seeking = (int8_t)(search.seeking ? search.direction : 0);
    out->scanning = (int8_t)(search.scanning ? search.direction : 0);
    out->minimum = RV_FIELD(band, RadioBand_minimum, u32);
    out->maximum = RV_FIELD(band, RadioBand_maximum, u32);
    out->step = RV_FIELD(band, RadioBand_step, u32);
    out->name = preset ? utf8(preset + RadioPreset_name) : "";
    out->text = utf8((const uint8_t *)model + RadioModel_radio_text);
    return RV_OK;
}

int rv_radio_play(rv_extension_handle self)
{
    (void)self;
    void *model;
    int result = control(&model);
    if (result != RV_OK)
        return result;
    const void *memos = NATIVE_CALL(VoiceMemos_Get)();
    if (memos && RV_FIELD(memos, VoiceMemos_recording, uint8_t))
        return RV_CONFLICT;
    if (play_state(model) != RV_RADIO_STATE_PLAYING)
        NATIVE_CALL(RadioModel_Start)(model);
    return RV_OK;
}

int rv_radio_pause(rv_extension_handle self)
{
    (void)self;
    void *model;
    int result = control(&model);
    if (result == RV_OK && play_state(model) == RV_RADIO_STATE_PLAYING)
        NATIVE_CALL(RadioModel_Pause)(model);
    return result;
}

int rv_radio_stop(rv_extension_handle self)
{
    (void)self;
    void *model;
    int result = control(&model);
    if (result == RV_OK && play_state(model) != RV_RADIO_STATE_STOPPED)
        NATIVE_CALL(RadioModel_Stop)(model);
    return result;
}

/* `khz` on the nearest step of the region, 0 outside of it. */
static uint32_t on_step(void *model, uint32_t khz)
{
    const uint8_t *band = (const uint8_t *)model + RadioModel_band;
    uint32_t minimum = RV_FIELD(band, RadioBand_minimum, u32),
             maximum = RV_FIELD(band, RadioBand_maximum, u32),
             step = RV_FIELD(band, RadioBand_step, u32);
    if (!step || khz < minimum || khz > maximum)
        return 0;
    khz = minimum + (khz - minimum + step / 2) / step * step;
    return khz > maximum ? khz - step : khz;
}

int rv_radio_tune(rv_extension_handle self, uint32_t khz)
{
    (void)self;
    void *model;
    int result = control(&model);
    if (result != RV_OK)
        return result;
    khz = on_step(model, khz);
    if (!khz)
        return RV_BAD_ARGUMENT;
    if (khz != RV_FIELD(model, RadioModel_frequency, u32))
        NATIVE_CALL(RadioModel_SetFrequency)(model, khz, 0);
    return RV_OK;
}

static int search_from(int direction, int scan)
{
    void *model;
    int result = control(&model);
    if (result == RV_OK && direction && play_state(model) != RV_RADIO_STATE_PLAYING)
        result = RV_CONFLICT;
    if (result == RV_OK && direction) {
        search.direction = direction > 0 ? 1 : -1;
        search.scanning = (uint8_t)scan;
        seek(model);
        tell();
    }
    return result;
}

int rv_radio_seek(rv_extension_handle self, int direction)
{
    (void)self;
    return direction ? search_from(direction, 0) : RV_BAD_ARGUMENT;
}

int rv_radio_scan(rv_extension_handle self, int direction)
{
    (void)self;
    return search_from(direction, 1);
}

int rv_radio_preset_get(uint32_t index, struct rv_radio_preset *preset)
{
    if (!preset || preset->size != sizeof *preset)
        return RV_BAD_ARGUMENT;
    if (!rvx_ready())
        return RV_NOT_READY;
    void *model = model_get();
    if (!model || index >= RV_FIELD(presets_of(model), Array_count, u32))
        return RV_NOT_FOUND;
    const uint8_t *entry =
        NATIVE_CALL(RadioPresets_GetAt)(presets_of(model), (int)index);
    if (!entry)
        return RV_NOT_FOUND;
    preset->khz = RV_FIELD(entry, RadioPreset_frequency, u32);
    preset->name = utf8(entry + RadioPreset_name);
    return RV_OK;
}

/* Apple keeps the stations of a region for its file, and a copy for the screen. Its own
 * button changes both for the tuned frequency only. */
static void preset_change(void *model, uint32_t khz, void *old)
{
    typedef void *(*Stations)(void *);
    typedef void (*Append)(void *, void **);
    typedef void (*Notify)(void *, uint32_t, uint32_t);
    void *service = RV_FIELD(model, RadioModel_tuner, void *), *presets = presets_of(model);
    void *stations =
        RV_METHOD(service, RadioTunerService_get_stations_method, Stations)(service);
    NATIVE_CALL(RadioStations_Set)(stations, khz, !old);
    if (old) {
        NATIVE_CALL(RadioPresets_Remove)(presets, old);
    } else {
        /* The array frees it with Apple's delete. A station has no name yet. */
        void *preset = NATIVE_CALL(Runtime_OperatorNew)(RadioPreset_bytes);
        NATIVE_CALL(RadioPreset_Init)(preset, khz, "");
        RV_METHOD(presets, Array_append_method, Append)(presets, &preset);
    }
    RV_FIELD(model, RadioModel_presets_changed, uint8_t) = 1;
    RV_METHOD(model, Model_notify_method, Notify)(model, Notify_All, Property_RadioTitle);
}

int rv_radio_preset_set(rv_extension_handle self, uint32_t khz, int on)
{
    (void)self;
    void *model;
    int result = control(&model);
    if (result != RV_OK)
        return result;
    khz = on_step(model, khz);
    if (!khz)
        return RV_BAD_ARGUMENT;
    void *old = NATIVE_CALL(RadioPresets_Find)(presets_of(model), khz);
    if (!on == !old)
        return RV_OK;
    if (khz == RV_FIELD(model, RadioModel_frequency, u32))
        NATIVE_CALL(RadioModel_TogglePreset)(model);
    else
        preset_change(model, khz, old);
    return RV_OK;
}

int rv_radio_preset_step(rv_extension_handle self, int direction)
{
    (void)self;
    void *model;
    if (!direction)
        return RV_BAD_ARGUMENT;
    int result = control(&model);
    if (result != RV_OK)
        return result;
    if (!RV_FIELD(presets_of(model), Array_count, u32))
        return RV_NOT_FOUND;
    if (direction > 0)
        NATIVE_CALL(RadioModel_NextPreset)(model);
    else
        NATIVE_CALL(RadioModel_PreviousPreset)(model);
    return RV_OK;
}

static int idle(void)
{
    return !bound;
}

const struct rvx_library rvx_library __attribute__((used, section(".rvx.overlay"))) = {
    RVX_LIBRARY_MAGIC, rvx_library_exports, NULL, idle, NULL};
