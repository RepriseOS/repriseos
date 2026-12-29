/* SPDX-License-Identifier: GPL-3.0-only */

/* Apple's radio screen drawn by the interface (rv_interface_radio_set), and the presets
 * of the region. */

#include "drawn.h"

static const struct drawn_layout radio_layouts[] = {
    {RES_Radio_Screen, RES_Radio_Screen_Default_Layout, 0, RV_RADIO_VIEW_STATION},
    {RES_Radio_Screen, RES_Radio_Screen_Tuning_Layout, 0, RV_RADIO_VIEW_TUNING},
    {RES_Radio_Screen, RES_Radio_Screen_TuningJapan_Layout, 0, RV_RADIO_VIEW_TUNING},
    {RES_Radio_Screen, RES_Radio_Screen_Volume_Layout, 0, RV_RADIO_VIEW_VOLUME},
};

struct shown {
    struct rv_radio_screen radio; /* first: the callback gets it */
    u32 texts;                    /* counts the changes of the two texts */
};
_Static_assert(sizeof(struct shown) <= DRAWN_STATE_WORDS * 4, "drawn state");

/* Apple frees its texts as they change. */
static char title[64], text[200];
static u32 changes;

static void follow(char *kept, u32 capacity, const char *now)
{
    if (page_drawn_text(kept, capacity, now))
        changes++;
}

static uint8_t state_of(void *model)
{
    /* Apple's screen tells of a radio that plays also without one. */
    if (!NATIVE_CALL(RadioModel_IsTunerAttached)(model))
        return RV_RADIO_STOPPED;
    switch (RV_FIELD(model, RadioModel_play_state, uint8_t)) {
    case RadioPlayState_Playing:
        return RV_RADIO_PLAYING;
    case RadioPlayState_Paused:
        return RV_RADIO_PAUSED;
    default:
        return RV_RADIO_STOPPED;
    }
}

static void read_radio(void *top, const struct drawn_layout *l, void *shown)
{
    struct shown *out = shown;
    struct rv_radio_screen *r = &out->radio;
    void *model = NATIVE_CALL(RadioModel_Get)(), *volume = NATIVE_CALL(Volume_Get)();
    void *service = NATIVE_CALL(UI_FindServiceById)(Service_Radio);
    r->view = l->step;
    r->state = state_of(model);
    uint8_t scan = RV_FIELD(top, RadioScreenController_scan, uint8_t);
    r->scanning = (int8_t)(scan == 1 ? 1 : scan == 2 ? -1 : 0);
    r->khz = RV_FIELD(model, RadioModel_frequency, u32);
    r->preset = NATIVE_CALL(RadioPresets_Find)(
                    (uint8_t *)model + RadioModel_presets, r->khz) != NULL;
    const uint8_t *band = (const uint8_t *)model + RadioModel_band;
    r->minimum = RV_FIELD(band, RadioBand_minimum, u32);
    r->maximum = RV_FIELD(band, RadioBand_maximum, u32);
    r->step = RV_FIELD(band, RadioBand_step, u32);
    typedef u32 (*Method)(void *);
    r->volume = (uint16_t)RV_METHOD(volume, Volume_get_method, Method)(volume);
    r->volume_max =
        (uint16_t)RV_METHOD(volume, Volume_effective_ceiling_method, Method)(volume);
    follow(title, sizeof title,
           service ? NATIVE_CALL(ResourceService_GetString)(service, Property_RadioTitle)
                   : NULL);
    follow(text, sizeof text,
           NATIVE_CALL(NativeString_GetUtf8)(
               (struct NativeString *)((uint8_t *)model + RadioModel_radio_text)));
    r->title = title;
    r->text = text;
    out->texts = changes;
}

struct drawn_group page_radio_group = {
    .layouts = radio_layouts,
    .count = sizeof radio_layouts / sizeof *radio_layouts,
    .read = read_radio};

int rv_interface_radio_set(rv_extension_handle self, const char *screen)
{
    return page_drawn_set(&page_radio_group, (Pkg *)self, screen, 1, 1);
}

int rv_radio_preset_get(uint32_t index, struct rv_radio_preset *preset)
{
    if (!preset || preset->size != sizeof *preset)
        return RV_BAD_ARGUMENT;
    if (!rvx_ready())
        return RV_NOT_READY;
    uint8_t *presets = (uint8_t *)NATIVE_CALL(RadioModel_Get)() + RadioModel_presets;
    if (index >= RV_FIELD(presets, Array_count, u32))
        return RV_NOT_FOUND;
    void *entry = NATIVE_CALL(RadioPresets_GetAt)(presets, (int)index);
    if (!entry)
        return RV_NOT_FOUND;
    const char *name = NATIVE_CALL(NativeString_GetUtf8)(
        (struct NativeString *)((uint8_t *)entry + RadioPreset_name));
    preset->khz = RV_FIELD(entry, RadioPreset_frequency, u32);
    preset->name = name ? name : "";
    return RV_OK;
}
