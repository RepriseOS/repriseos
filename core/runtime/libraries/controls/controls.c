/* SPDX-License-Identifier: GPL-3.0-only */

/* The controls extensions add to Now Playing, and which of Apple's show.
 *
 * Select steps Now Playing through its layouts: the song position, Genius, the
 * rating, shuffle. An extension's control comes after the rating. It shows on a
 * copy of Apple's shuffle layout, with a copy of its option bar. There are two
 * copies, and the controls take turns on them, so Apple's own change of layout
 * slides one control out and the next one in. The copies keep Apple's events but
 * for Select and the wheel, whose handler names lead to action() below. The four
 * second timeout, a held Select and the other buttons are Apple's.
 *
 * After the last control HandleSelectRating runs, as if the rating had been left:
 * Apple decides between shuffle, chapter pictures, lyrics and the song position.
 *
 * A page is a canvas over Now Playing. It opens when Apple's steps have ended at the
 * song position, which then is below it.
 *
 * Based on Playback Controls by DrRetroMod (extensions#69).
 *
 * A core library (library.c): it loads at boot when a started extension declares
 * controls, or for an import. It stays once its hooks are bound. */

#include "runtime/internal.h"
#include "osos.h"
#include "runtime/ui/native/native_layout.h"
#include "runtime/ui/screen.h"
#include "runtime/ui/screens.h"
#include "runtime/ui/pages.h"
#include "runtime/hooks/core_sites.h"
#include "runtime/services/ui_timer.h"
#include "resident/string_equal.h"
#include "osos-2.0.5.h"
#include "rv_api.h"
#include "rv_interface.h"
#include "rv_sites.h"

enum {
    STRIPS = 2,
    VALUES = OptionBarView_MaxSegments,
    ICON_WIDTH = 32,
    ICON_HEIGHT = 14,
    LEVELS = 33,
    STRIP_HEIGHT = 27, /* of the well, from the top of the bar's view */
    ICON_GAP = 12,     /* between the icon and the well */
    LAYOUT_IDS = 8, /* the layout, then its instance list and view bindings */
    NOWHERE = 0xffffffffu,
};

/* As long as Apple's names, which they replace in the copied events. */
#define SELECT "HandleSelectRepriseSlider"
#define WHEEL "HandleWheelRepriseSlider"
#define APPLE_SELECT "HandleSelectShuffleSlider"
#define APPLE_WHEEL "HandleWheelShuffleSlider"
_Static_assert(sizeof SELECT == sizeof APPLE_SELECT && sizeof WHEEL == sizeof APPLE_WHEEL,
               "a handler name is replaced in place");

/* One copy of the shuffle strip. */
static struct strip {
    uint32_t template, layout, texts, icon;
} strips[STRIPS];

/* The control on screen: `index` counts all that are declared. */
static struct {
    u32 index;
    uint8_t strip;
} now = {NOWHERE, 0};

static uint8_t bound, built, hidden[RV_STOCK_CONTROL_COUNT];

static int same(const char *a, const char *b)
{
    return a && reprise_string_equal(a, b);
}

static const struct rv_control *controls_of(const Pkg *p, u32 *count)
{
    const struct rvx_descriptor *d =
        p->state == 2 && !p->modules[0].loading ? p->modules[0].desc : NULL;
    *count = d ? d->control_count : 0;
    return d ? (const struct rv_control *)d->controls : NULL;
}

/* Declared control `index` in load order and its extension, NULL past the last. */
static const struct rv_control *control_at(u32 index, Pkg **owner)
{
    for (Pkg *p = rvx_packages; p; p = p->next) {
        u32 count;
        const struct rv_control *list = controls_of(p, &count);
        if (index < count) {
            *owner = p;
            return list + index;
        }
        index -= count;
    }
    return NULL;
}

static int available(Pkg *p, const struct rv_control *c)
{
    if (!c->screen &&
        (c->value_count < 2 || c->value_count > VALUES || !c->value || !c->set))
        return 0;
    if (!rvx_plays(c->kinds))
        return 0;
    if (!c->available)
        return 1;
    struct context ctx = {.self = p, .row = -1};
    u32 outer = rvx_enter(p);
    int shown = c->available((const struct rv_context *)&ctx);
    rvx_leave(outer);
    return shown != 0;
}

/* The first available control from `*index` on, a page or a strip. */
static const struct rv_control *next_of(u32 *index, int page, Pkg **owner)
{
    const struct rv_control *c;
    while ((c = control_at(*index, owner)) &&
           ((c->screen != NULL) != page || !available(*owner, c)))
        ++*index;
    return c;
}

static u32 value_of(Pkg *p, const struct rv_control *c)
{
    struct context ctx = {.self = p, .row = -1};
    u32 outer = rvx_enter(p);
    u32 value = (u32)c->value((const struct rv_context *)&ctx);
    rvx_leave(outer);
    return value < c->value_count ? value : 0;
}

static void set_value(Pkg *p, const struct rv_control *c, u32 value)
{
    struct context ctx = {.self = p, .row = -1};
    u32 outer = rvx_enter(p);
    c->set((const struct rv_context *)&ctx, (int)value);
    rvx_leave(outer);
}

/* The copies of the strip. */

static uint32_t length(const char *s)
{
    uint32_t n = 0;
    while (s[n])
        n++;
    return n;
}

static void rename_handler(uint8_t *events, uint32_t bytes, const char *from, const char *to)
{
    uint32_t n = length(from);
    for (uint32_t at = 0; at + n <= bytes; at++) {
        uint32_t i = 0;
        while (i < n && events[at + i] == (uint8_t)from[i])
            i++;
        for (uint32_t j = 0; i == n && j < n; j++)
            events[at + j] = (uint8_t)to[j];
    }
}

static int build_strip(struct strip *s, uint8_t *scratch)
{
    uint32_t bytes;
    s->template = core_templates_copy(RES_NowPlaying_ShuffleSelector_Template, 0, -1);
    uint32_t ids = s->template ? core_resource_take(LAYOUT_IDS + VALUES + 1) : 0;
    if (!ids)
        return 0;
    s->layout = ids;
    s->texts = ids + LAYOUT_IDS;
    s->icon = s->texts + VALUES;
    uint32_t next = ids + 1;
    struct layout_clone c = {RES_NowPlaying_Screen_Shuffle,
                             s->layout,
                             0,
                             0,
                             0,
                             RES_NowPlaying_ShuffleSelector_Template,
                             s->template,
                             NULL,
                             0};
    if (!core_clone_layout(&c, &next, scratch, CORE_CLONE_SCRATCH_BYTES) || next > s->texts)
        return 0;
    const void *stock_events = stock(Resource_SEVT, RES_NowPlaying_Screen_Shuffle, &bytes);
    uint8_t *events = stock_events ? osos_import_alloc(bytes) : NULL;
    if (!events)
        return 0;
    for (uint32_t i = 0; i < bytes; i++)
        events[i] = ((const uint8_t *)stock_events)[i];
    rename_handler(events, bytes, APPLE_SELECT, SELECT);
    rename_handler(events, bytes, APPLE_WHEEL, WHEEL);
    set(Resource_SEVT, s->layout, events, bytes);
    osos_import_free(events);
    return 1;
}

/* Builds both copies and lists their layouts in Now Playing's screen. Apple reads that
 * list when Now Playing opens, and switching to a layout it lacks crashes. A template
 * needs Apple's views, which exist once its start has ended. So this runs between the two. */
static void build(void)
{
    Pkg *p;
    const struct rv_control *c;
    u32 index = 0;
    while ((c = control_at(index, &p)) && c->screen)
        index++;
    if (built || !c)
        return;
    uint32_t bytes;
    uint8_t *scratch = osos_import_alloc(CORE_CLONE_SCRATCH_BYTES);
    if (!scratch)
        return;
    int done = 1;
    for (unsigned i = 0; done && i < STRIPS; i++)
        done = build_strip(&strips[i], scratch);
    const void *layouts = done ? stock(Resource_SLst, RES_NowPlaying_Screen, &bytes) : NULL;
    uint32_t entry_bytes;
    const uint8_t *entry =
        layouts ? core_block_with_word(layouts, ScreenLayoutEntry_layout,
                                       RES_NowPlaying_Screen_Shuffle, &entry_bytes)
                : NULL;
    done = entry && bytes + STRIPS * (8 + entry_bytes) <= CORE_CLONE_SCRATCH_BYTES;
    if (done) {
        struct core_writer w = {scratch, 0};
        core_write_bytes(&w, layouts, bytes);
        for (unsigned i = 0; i < STRIPS; i++) {
            uint32_t id[2] = {ScreenLayoutEntry_layout, strips[i].layout};
            uint32_t begin = core_write_block_begin(&w, 0);
            core_write_copy(&w, entry, entry_bytes, id, 1);
            core_write_block_end(&w, begin);
        }
        core_write_word_at(&w, 0, core_blocks_count(layouts) + STRIPS);
        set(Resource_SLst, RES_NowPlaying_Screen, scratch, w.at);
    }
    osos_import_free(scratch);
    built = (uint8_t)done;
}

static uint8_t *view_in(const struct strip *s, uint32_t stock_view)
{
    void *template = NATIVE_CALL(UI_ResolveTemplateView)(NATIVE_CALL(UI_GetLayoutManager)(),
                                                         s->template, NULL);
    /* The copy numbers its views in the order of Apple's template. */
    return template ? NATIVE_CALL(View_FindViewById)(
                          template, s->template + 1 +
                                        (stock_view == RES_ShuffleSlider_Icon_View))
                    : NULL;
}

/* Calls `with` for a view and the one that shows its old content in a slide. */
static void both(uint8_t *view, void (*with)(uint8_t *, const void *), const void *data)
{
    if (!view)
        return;
    with(view, data);
    uint8_t *linked = RV_METHOD(view, View_linked_view_method, uint8_t *(*)(void *))(view);
    if (linked && linked != view)
        with(linked, data);
}

struct labels {
    uint32_t texts, count;
};

static void put_labels(uint8_t *bar, const void *data)
{
    const struct labels *l = data;
    RV_FIELD(bar, OptionBarView_segment_count, uint32_t) = l->count;
    for (uint32_t i = 0; i < l->count; i++)
        RV_FIELD(bar, OptionBarView_segments + i * OptionBarSegment_bytes + OptionBarSegment_string,
                 uint32_t) = l->texts + i;
}

static void put_icon(uint8_t *view, const void *data)
{
    RV_FIELD(view, View_property, uint32_t) = *(const uint32_t *)data;
    NATIVE_CALL(BitmapView_InvalidateBitmap)(view);
}

/* The room left of the well in a bar `width` wide. OptionBarView_Draw centres the values,
 * each with the same padding of at most 32 px. */
static int32_t inset(uint8_t *bar, Pkg *p, const struct rv_control *c, int32_t width)
{
    int32_t total = 0, count = (int32_t)c->value_count;
    for (int32_t i = 0; i < count; i++)
        total += NATIVE_CALL(GraphicsContext_MeasureUtf8)(bar + OptionBarView_context,
                                                          rvx_text(p, c->values[i]));
    int32_t padding = (width - total) / count;
    padding = padding > 32 ? 32 : padding;
    return total < width && padding >= 2 ? (width - total - count * padding) / 2 : 0;
}

/* Where the icon goes: its right edge from the left of the bar, and its size. */
struct place {
    int32_t right, width, height;
};

/* The constraints are (view, rule, value) for the top, left, bottom and right edge.
 * Apple's hang the icon on the bar's top and left; left and bottom give its size. */
static void put_place(uint8_t *view, const void *data)
{
    const struct place *at = data;
    int32_t edges[12];
    for (unsigned i = 0; i < 12; i++)
        edges[i] = RV_FIELD(view, View_constraints + 4 * i, int32_t);
    edges[2] = (STRIP_HEIGHT - at->height) / 2;
    edges[5] = at->width;
    edges[8] = at->height;
    edges[11] = at->right;
    NATIVE_CALL(View_SetEdgeConstraints)(view, edges, 0);
}

/* The colour of Apple's shuffle icon, which a theme may have changed. */
static uint32_t icon_ink(void)
{
    const uint8_t *g = NATIVE_CALL(ResourceService_GetBitmap)(
        NATIVE_CALL(UI_GetResourceService)(), RES_NowPlaying_Large_Shuffle_Image);
    uint32_t ink = 0, best = 0;
    if (!g || RV_FIELD(g, BMap_format, uint16_t) != BMapFormat_Indexed8)
        return 0;
    uint32_t colors = core_word_at(g, BMap_payload);
    for (uint32_t i = 0; i < colors && i < 256; i++) {
        uint32_t entry = core_word_at(g, BMap_payload + 4 + i * 4);
        if (entry >> 24 > best) {
            best = entry >> 24;
            ink = entry & 0xffffff;
        }
    }
    return ink;
}

/* Stores the control's icon under `id` in the colour of the shuffle icon. 0 without
 * a usable one. */
static int store_icon(Pkg *p, const struct rv_bitmap *icon, uint32_t id, struct place *at)
{
    u32 bytes = 0;
    uint8_t *mask = icon && icon->asset ? rvx_bitmap_load(p, icon->asset, &bytes) : NULL;
    if (!mask)
        return 0;
    int32_t h = 0, w = 0;
    uint32_t stride = 0;
    if (bytes >= BMap_payload && RV_FIELD(mask, BMap_format, uint16_t) == BMapFormat_Mask8) {
        h = RV_FIELD(mask, BMap_bounds + 8, int32_t);
        w = RV_FIELD(mask, BMap_bounds + 12, int32_t);
        stride = RV_FIELD(mask, BMap_stride, uint16_t);
    }
    uint32_t head = BMap_payload + 4 + LEVELS * 4;
    uint8_t *image = NULL;
    if (h > 0 && h <= ICON_HEIGHT && w > 0 && w <= ICON_WIDTH && stride >= (uint32_t)w &&
        stride * (uint32_t)h <= bytes - BMap_payload)
        image = rvx_alloc(NULL, head + (uint32_t)(w * h));
    if (image) {
        NATIVE_CALL(Memory_Zero)(image, (int32_t)head);
        RV_FIELD(image, BMap_format, uint16_t) = BMapFormat_Indexed8;
        RV_FIELD(image, BMap_stride, uint16_t) = (uint16_t)w;
        RV_FIELD(image, BMap_depth, uint16_t) = 8;
        RV_FIELD(image, BMap_bounds + 8, int32_t) = h;
        RV_FIELD(image, BMap_bounds + 12, int32_t) = w;
        RV_FIELD(image, BMap_payload_bytes, uint32_t) =
            head - BMap_payload + (uint32_t)(w * h);
        RV_FIELD(image, BMap_payload, uint32_t) = LEVELS;
        uint32_t ink = icon_ink();
        for (uint32_t i = 0; i < LEVELS; i++)
            RV_FIELD(image, BMap_payload + 4 + i * 4, uint32_t) =
                ink | (i * 255 / (LEVELS - 1)) << 24;
        for (int32_t y = 0; y < h; y++)
            for (int32_t x = 0; x < w; x++)
                image[head + (uint32_t)(y * w + x)] =
                    (uint8_t)((mask[BMap_payload + (uint32_t)y * stride + (uint32_t)x] *
                                   (LEVELS - 1) + 127) / 255);
        at->width = w;
        at->height = h;
        set(Resource_BMap, id, image, head + (uint32_t)(w * h));
        rvx_free(NULL, image);
    }
    rvx_free(p, mask);
    return image != NULL;
}

static void fill(const struct strip *s, Pkg *p, const struct rv_control *c)
{
    for (uint32_t i = 0; i < c->value_count; i++) {
        const char *text = rvx_text(p, c->values[i]);
        set(Resource_String, s->texts + i, text, length(text) + 1);
    }
    struct labels labels = {s->texts, c->value_count};
    uint8_t *bar = view_in(s, RES_ShuffleSlider_Option_View);
    both(bar, put_labels, &labels);
    struct place at = {0, 0, 0};
    uint32_t icon = store_icon(p, c->icon, s->icon, &at) ? s->icon : 0;
    uint8_t *view = view_in(s, RES_ShuffleSlider_Icon_View);
    if (bar && icon) {
        at.right = inset(bar, p, c, RV_FIELD(bar, View_bounds + Rect_right, int32_t) -
                                        RV_FIELD(bar, View_bounds + Rect_left, int32_t)) -
                   ICON_GAP;
        both(view, put_place, &at);
    }
    both(view, put_icon, &icon);
}

/* The steps of Select. */

static int on_screen(void)
{
    return built && now.index != NOWHERE &&
           RV_FIELD(NATIVE_CALL(UI_GetLayoutManager)(), LayoutManager_layout, uint32_t) ==
               strips[now.strip].layout;
}

static void *option_bar(void)
{
    uint8_t *view = view_in(&strips[now.strip], RES_ShuffleSlider_Option_View);
    return view ? NATIVE_CALL(Object_GetInterface)(view, Interface_OptionBar) : NULL;
}

/* Shows the first available control from `index` on; 0 when there is none. */
static int show(void *controller, u32 index)
{
    Pkg *p;
    const struct rv_control *c = next_of(&index, 0, &p);
    if (!c || !built)
        return 0;
    now.strip ^= 1;
    now.index = index;
    fill(&strips[now.strip], p, c);
    /* As Now Playing's own requests for a layout. */
    RV_FIELD(NATIVE_CALL(UI_GetLayoutManager)(), LayoutManager_saved_transition, uint16_t) =
        Transition_ControlSlide;
    typedef void (*switch_fn)(void *, u32, u32, u32);
    ((switch_fn)osos_method(controller, ScreenController_switch_layout_method))(
        controller, strips[now.strip].layout, 0, 1);
    void *bar = option_bar();
    if (bar)
        NATIVE_CALL(OptionBarView_SetSelected)(bar, value_of(p, c));
    NATIVE_CALL(NowPlaying_RestartTimer)(controller);
    return 1;
}

/* The wheel moved the highlight: the option bar does that itself. */
static void turned(void *controller)
{
    Pkg *p;
    const struct rv_control *c = on_screen() ? control_at(now.index, &p) : NULL;
    void *bar = c ? option_bar() : NULL;
    if (bar) {
        u32 value = RV_FIELD(bar, OptionBarView_selected, uint32_t);
        if (value < c->value_count && value != value_of(p, c))
            set_value(p, c, value);
    }
    NATIVE_CALL(NowPlaying_RestartTimer)(controller);
}

/* A rating that was changed goes back to the song position. */
static int rating_changed(void *controller)
{
    return RV_FIELD(controller, MusicNowPlayingScreenController_rating_changed, uint8_t) != 0;
}

/* Opens page `index`, which is `c` of `p`, over `controller`'s screen. */
static int open_page(Pkg *p, const struct rv_control *c, u32 index, void *controller)
{
    int result = rvx_open(p, c->screen, NULL, controller);
    struct frame *f = result == RV_OK ? rvx_shown() : NULL;
    if (f && f->ctx.self == p && same(f->screen->id, c->screen))
        f->control = (uint16_t)(index + 1);
    return result;
}

/* Apple's change of layout ends a few passes of the main loop after its step. */
enum { STEP_POLL_MS = 10, STEP_POLLS = 30 };

static void step_tick(struct rvx_ui_timer *);
static struct rvx_ui_timer step_timer = {.fired = step_tick};
static struct {
    void *controller;
    uint32_t layout;
    uint8_t polls;
} step;

static uint32_t layout_now(void)
{
    return RV_FIELD(NATIVE_CALL(UI_GetLayoutManager)(), LayoutManager_layout, uint32_t);
}

/* Opens the first page when Apple's steps ended at the song position. */
static void step_tick(struct rvx_ui_timer *timer)
{
    if (rvx_top_controller() != step.controller || rvx_locked())
        return;
    uint32_t layout = layout_now();
    if (layout == step.layout && step.polls) {
        step.polls--;
        rvx_ui_timer_start(timer, STEP_POLL_MS);
        return;
    }
    Pkg *p;
    u32 index = 0;
    const struct rv_control *c =
        layout == RES_NowPlaying_Screen_Progress ? next_of(&index, 1, &p) : NULL;
    if (c)
        open_page(p, c, index, step.controller);
}

/* After one of Apple's steps, which left `layout`. */
static void steps_ended(void *controller, uint32_t layout)
{
    Pkg *p;
    u32 index = 0;
    if (!next_of(&index, 1, &p))
        return;
    step.controller = controller;
    step.layout = layout;
    step.polls = STEP_POLLS;
    rvx_ui_timer_start(&step_timer, 1);
}

/* Closes `f` and the pages below it. Those above the last go without a change on the
 * display, which then slides from `f` to the screen the pages opened over. */
static void close_pages(struct frame *f)
{
    uint16_t *saved = rvx_saved_transition();
    while (f->parent && f->parent->control && !f->parent->leaving &&
           f->parent->ctx.controller ==
               RV_FIELD(f->ctx.controller, ScreenController_below, void *)) {
        struct frame *below = f->parent;
        *saved = Transition_Hidden;
        NATIVE_CALL(ScreenController_PopSelf)(f->ctx.controller, 0);
        if (*saved == Transition_Hidden)
            *saved = Transition_Standard;
        if (below->ctx.controller != rvx_top_controller())
            return;
        f = below;
    }
    rvx_pop_frame(f);
}

/* The next page opens over this one, so one that cannot open changes nothing. */
static void page_left(struct frame *f, int back)
{
    Pkg *p;
    u32 index = f->control;
    if (f->ctx.controller != rvx_top_controller())
        return;
    const struct rv_control *c = back ? NULL : next_of(&index, 1, &p);
    if (!c || open_page(p, c, index, f->ctx.controller) != RV_OK)
        close_pages(f);
}

static u32 action(u32 controller, u32 name, u32 arg, const void *next)
{
    const char *handler = (const char *)name;
    void *screen = (void *)controller;
    int select = same(handler, SELECT), wheel = same(handler, WHEEL);
    if (arg == ActionSupportQuery || !handler)
        return select || wheel ? 1 : rvx_next(next, controller, name, arg, 0, 0, 0);
    if (wheel) {
        turned(screen);
        return 1;
    }
    if (select) {
        if (now.index != NOWHERE && show(screen, now.index + 1))
            return 1;
        now.index = NOWHERE;
        uint32_t left = layout_now();
        u32 result = rvx_next(next, controller, (u32) "HandleSelectRating", arg, 0, 0, 0);
        steps_ended(screen, left);
        return result;
    }
    if (same(handler, "HandleSelectGenius") && hidden[RV_STOCK_CONTROL_RATING])
        handler = "HandleSelectRating";
    int rating = same(handler, "HandleSelectRating") && !rating_changed(screen);
    if (rating && show(screen, 0))
        return 1;
    int ends = rating || same(handler, APPLE_SELECT) || same(handler, "HandleSelectChapterArt") ||
               same(handler, "HandleSelectExtraInfo");
    uint32_t left = layout_now();
    u32 result = rvx_next(next, controller, (u32)handler, arg, 0, 0, 0);
    if (ends)
        steps_ended(screen, left);
    return result;
}

/* (controller, CppString *): the song position was left for Genius or the rating. */
static u32 after_scrub(u32 controller, u32 event, const void *next)
{
    const char *layout = event ? *(const char *const *)event : NULL;
    int genius = same(layout, "GotoGeniusLayout");
    int leave = same(layout, "GotoRatingLayout");
    if (genius && hidden[RV_STOCK_CONTROL_GENIUS]) {
        if (!hidden[RV_STOCK_CONTROL_RATING])
            return (u32)NATIVE_CALL(NowPlaying_HandleSelectGenius)((void *)controller);
        leave = 1;
    }
    if (leave && hidden[RV_STOCK_CONTROL_RATING]) {
        if (show((void *)controller, 0))
            return 1;
        uint32_t left = layout_now();
        u32 result = (u32)NATIVE_CALL(NowPlaying_HandleSelectRating)((void *)controller);
        steps_ended((void *)controller, left);
        return result;
    }
    return rvx_next(next, controller, event, 0, 0, 0, 0);
}

static u32 skip_slider(u32 model, const void *next)
{
    u32 skip = rvx_next(next, model, 0, 0, 0, 0, 0);
    return skip || hidden[RV_STOCK_CONTROL_SHUFFLE];
}

static const struct rvx_hook hooks[] = {
    {RV_SITE_NowPlaying_Action_slot, (u32)action, INT16_MIN, RV_HOOK_MODE_FILTER, 0},
    {RV_SITE_NowPlaying_SecondaryAction_slot, (u32)action, INT16_MIN, RV_HOOK_MODE_FILTER, 0},
    {RV_SITE_MusicNowPlaying_AfterScrub_call, (u32)after_scrub, INT16_MIN, RV_HOOK_MODE_FILTER,
     0},
    {RV_SITE_MusicNowPlaying_SkipSlider_call, (u32)skip_slider, INT16_MIN, RV_HOOK_MODE_FILTER,
     0},
};

static void bind(void)
{
    for (unsigned i = 0; !bound && i < sizeof hooks / sizeof hooks[0]; i++)
        rvx_bind_core(&hooks[i]);
    bound = 1;
}

/* A control of `p` has another value: the bar on screen shows it. */
static void refresh(Pkg *p)
{
    Pkg *owner;
    const struct rv_control *c = on_screen() ? control_at(now.index, &owner) : NULL;
    void *bar = c && (!p || p == owner) ? option_bar() : NULL;
    if (bar)
        NATIVE_CALL(OptionBarView_SetSelected)(bar, value_of(owner, c));
}

/* The calls. */

int rv_stock_control_show(rv_extension_handle self, enum rv_stock_control which, int shown)
{
    if (!self || (u32)which >= RV_STOCK_CONTROL_COUNT)
        return RV_BAD_ARGUMENT;
    bind();
    hidden[which] = !shown;
    if (rvx_pages_library())
        rvx_pages_library()->rows_changed();
    return RV_OK;
}

int rv_stock_control_shown(rv_extension_handle self, enum rv_stock_control which)
{
    return self && (u32)which < RV_STOCK_CONTROL_COUNT && !hidden[which];
}

static struct frame *canvas_of(const Pkg *p)
{
    for (struct frame *f = rvx_top; f; f = f->parent)
        if (f->screen->kind == RV_SCREEN_KIND_CANVAS && rvx_drawer(f) == p) {
            f->reads_rows = 1;
            return f;
        }
    return NULL;
}

int rv_control_get(rv_extension_handle self, uint32_t index, struct rv_control_info *out)
{
    if (!self || !out || out->size < sizeof *out)
        return RV_BAD_ARGUMENT;
    u32 size = out->size;
    *out = (struct rv_control_info){.size = size, .extension = ""};
    struct frame *f = canvas_of((Pkg *)self);
    for (int page = 0; page < 2; page++) {
        Pkg *p;
        u32 i = 0;
        const struct rv_control *c;
        while ((c = next_of(&i, page, &p)) && index) {
            index--;
            i++;
        }
        if (!c)
            continue;
        out->control = i;
        out->label = rvx_text(p, c->label);
        out->extension = p->id;
        out->page = page;
        if (page)
            return RV_OK;
        out->value_count = c->value_count;
        for (u32 v = 0; v < c->value_count; v++)
            out->values[v] = rvx_text(p, c->values[v]);
        out->value = value_of(p, c);
        out->icon = f && c->icon ? rvx_cached_bitmap(p, &f->bitmaps,
                                                     (const struct bitmap *)c->icon, NULL)
                                 : NULL;
        return RV_OK;
    }
    return RV_NOT_FOUND;
}

int rv_control_set(rv_extension_handle self, uint32_t control, uint32_t value)
{
    Pkg *p;
    const struct rv_control *c = self ? control_at(control, &p) : NULL;
    if (!self || (c && (c->screen || value >= c->value_count)))
        return RV_BAD_ARGUMENT;
    if (!c || !available(p, c))
        return RV_NOT_FOUND;
    set_value(p, c, value);
    refresh(p);
    if (rvx_pages_library())
        rvx_pages_library()->rows_changed();
    return RV_OK;
}

int rv_control_open(rv_extension_handle self, uint32_t control)
{
    Pkg *p;
    const struct rv_control *c = self ? control_at(control, &p) : NULL;
    if (!self || (c && !c->screen))
        return RV_BAD_ARGUMENT;
    if (!c || !available(p, c))
        return RV_NOT_FOUND;
    if (rvx_drawing || rvx_layers_painting())
        return RV_BAD_CONTEXT;
    if (!rvx_top_controller() || rvx_locked())
        return RV_NOT_READY;
    return open_page(p, c, control, rvx_top_controller());
}

static int idle(void)
{
    return !bound;
}

static const struct rvx_controls_calls calls = {bind, build, refresh, page_left};

const struct rvx_library rvx_library __attribute__((used, section(".rvx.overlay"))) = {
    RVX_LIBRARY_MAGIC, rvx_library_exports, NULL, idle, &calls};
