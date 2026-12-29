/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright 2026 the RepriseOS and RevolaOS authors.
 * Based on the UI resources by lgreitis.
 */
/* The stock screens a declared screen of each kind is cloned from: text page,
 * slider, canvas, dialog, progress and stock screen. */

#include "native_layout.h"

/* Ids of a text page: id screen, +1 layout, +2 title, +3.. layout clones, +8..
 * one source per paragraph, bound to the text template's views by the layout. */
int core_clone_text(struct core_screen *s)
{
    uint32_t next = s->id + 3, rows = CORE_SCREEN_ROWS(s);
    uint8_t *scratch = osos_import_alloc(CORE_CLONE_SCRATCH_BYTES);
    if (!scratch)
        return 0;

    for (uint32_t i = 0; i < s->declaration->text.count; i++)
        core_set_source(rows + i, rows + i, 1);
    if (!s->text_template)
        s->text_template = core_text_template(s);
    uint32_t template = s->text_template;
    if (!template) {
        osos_import_free(scratch);
        return 0;
    }
    core_set_source(s->id + 2, s->id + 2, 1);

    uint32_t none = 0; /* the Legal controller handles Menu itself: no layout events */
    struct layout_clone c = {RES_Settings_Legal_Layout,
                             s->id + 1,
                             RES_StatusBarWhite_Text,
                             s->id + 2,
                             0,
                             RES_Settings_Legal_Template,
                             template,
                             NULL,
                             0};
    int built =
        core_clone_layout(&c, &next, scratch, CORE_CLONE_SCRATCH_BYTES) && next <= rows;
    if (built) {
        set(Resource_SEVT, s->id + 1, &none, 4);
        built = core_clone_screen(s->id, s->id + 1, RES_Settings_Legal_Screen,
                                  RES_Settings_Legal_Screen, 0, NULL, 0, &none, 4,
                                  scratch, CORE_CLONE_SCRATCH_BYTES);
    }
    osos_import_free(scratch);
    return built;
}

/* Copies layout `from` into `to` without the status bar's instance and, with
 * `background`, the full-screen background's, which would slide out with
 * layer 0. The copy's instance list takes id `list`. */
static int clone_bare(uint32_t from, uint32_t to, uint32_t list, int background,
                      uint8_t *scratch)
{
    uint32_t bytes, ssin_bytes, kept = 0;
    struct core_block block, instance;
    const void *slyt = stock(Resource_SLyt, from, &bytes);
    if (!slyt || core_blocks_count(slyt) != 1 || !core_block_at(slyt, 0, &block))
        return 0;
    const void *ssin = stock(Resource_SSin, core_word_at(block.data, 0), &ssin_bytes);
    if (!ssin || ssin_bytes > CORE_CLONE_SCRATCH_BYTES)
        return 0;
    struct core_writer w = {scratch, 4};
    for (uint32_t n = 0; core_block_at(ssin, n, &instance); n++) {
        uint32_t template = core_word_at(instance.data, SsinInstance_template);
        if (template == RES_StatusBar_Template ||
            (background && template == RES_FullScreenImage_Template))
            continue;
        uint32_t begin = core_write_block_begin(&w, instance.kind);
        core_write_bytes(&w, instance.data, instance.bytes);
        core_write_block_end(&w, begin);
        kept++;
    }
    core_write_word_at(&w, 0, kept);
    set(Resource_SSin, list, scratch, w.at);
    uint32_t words[2] = {12, list}; /* word 0 of the first block */
    w.at = 0;
    core_write_copy(&w, slyt, bytes, words, 1);
    set(Resource_SLyt, to, scratch, w.at);
    return 1;
}

/* Adds the template of the fixed rows to `layout`, which shows `body`: a copy of
 * its instance with view bindings of its own at `bindings`. `source` is the
 * view's source. */
static int add_fixed(uint32_t layout, uint32_t body, uint32_t bindings, uint32_t source,
                     uint8_t *scratch)
{
    uint32_t bytes, ssin_bytes, frame_bytes, count = 0, bound = 0;
    uint32_t fixed = core_template(CORE_TEMPLATE_CANVAS_FIXED);
    struct core_block block, instance;
    const void *slyt = stock(Resource_SLyt, layout, &bytes);
    if (!fixed || !slyt || core_blocks_count(slyt) != 1 || !core_block_at(slyt, 0, &block))
        return 0;
    uint32_t list = core_word_at(block.data, 0);
    const void *ssin = stock(Resource_SSin, list, &ssin_bytes);
    if (!ssin || ssin_bytes + 64 > CORE_CLONE_SCRATCH_BYTES)
        return 0;
    struct core_writer w = {scratch, 4};
    for (uint32_t n = 0; core_block_at(ssin, n, &instance); n++) {
        int copies = 1 + (core_word_at(instance.data, SsinInstance_template) == body);
        for (int i = 0; i < copies; i++, count++) {
            uint32_t words[] = {SsinInstance_view_bindings, bindings, SsinInstance_template,
                                fixed};
            uint32_t begin = core_write_block_begin(&w, instance.kind);
            core_write_copy(&w, instance.data, instance.bytes, words, i ? 2 : 0);
            core_write_block_end(&w, begin);
            if (i)
                bound = core_word_at(instance.data, SsinInstance_view_bindings);
        }
    }
    core_write_word_at(&w, 0, count);
    set(Resource_SSin, list, scratch, w.at);
    w.at = 0;
    core_write_word(&w, 1);
    uint32_t view = core_write_block_begin(&w, fixed + 1);
    core_write_word(&w, 1);
    uint32_t option = core_write_block_begin(&w, Resource_SORC);
    core_write_word(&w, source);
    core_write_block_end(&w, option);
    core_write_block_end(&w, view);
    set(Resource_VCvs, bindings, scratch, w.at);
    const void *frame = stock(Resource_VCrv, bound, &frame_bytes);
    if (frame)
        set(Resource_VCrv, bindings, frame, frame_bytes);
    core_clone_set_style(layout, fixed, InstanceStyle_InPlace, InstanceStyle_InPlace);
    return count > 1;
}

/* The menus a screen opens over pick how they leave by its layout's kind:
 * sets layout `layout` of screen `screen` to `kind`. The bank's SLst copy is
 * changed in place: a controller created afterwards reads it there. */
static void set_kind(uint32_t screen, uint32_t layout, uint32_t kind)
{
    uint32_t bytes;
    const void *slst = stock(Resource_SLst, screen, &bytes);
    uint8_t *entry = slst ? (uint8_t *)core_block_with_word(
                                slst, ScreenLayoutEntry_layout, layout, &bytes)
                          : NULL;
    if (entry)
        *(uint32_t *)(entry + ScreenLayoutEntry_kind) = kind;
}

/* Ids of a slider or canvas: id screen, +1 layout, +2 title, +3.. layout clones,
 * +8 the bar's or canvas view's source, +9 the value text's or the fixed rows', +10 the
 * layout a screen that reveals itself opens on and +11 its instance list, or a
 * full-screen canvas's. Both are the Brightness layout over a plain resource
 * screen controller. screens.c replaces a slider's event slot, canvas.c a
 * canvas's. The full-screen background stays under a canvas too: Settings
 * shares it, so it holds still when the screen opens or closes. Otherwise it
 * enters into the window on a pop, in front of the layer the leaving screen
 * slides out on.
 *
 * A screen that reveals itself opens as Cover Flow does:
 * - It opens on a layout without the status bar and the full-screen
 *   background, and switches to its full layout when the push ends
 *   (screens.c). The bar then enters as Cover Flow's does.
 * - Its layouts take Cover Flow's kind. The menus it opens over pick how they
 *   leave by that kind, so they slide away on layer 0 as they do for Cover Flow.
 * - Cover Flow draws on a hardware layer of its own. The screen's template
 *   stays still in layer 2, below layer 0, while it enters and leaves.
 *
 * A full-screen canvas has one layout, the Brightness layout without the
 * status bar. When it reveals itself it stays on that layout.
 *
 * A canvas has its full layout twice, over the two canvas templates. A canvas
 * over a canvas takes the layout whose template is not on screen (moves.c), so
 * the two move. Both layouts share the template of the fixed rows and Apple's
 * status bar, which stay still. */
static int clone_brightness(struct core_screen *s, uint32_t template,
                            const struct view_sources *views, const void *events,
                            uint32_t event_bytes)
{
    uint32_t next = s->id + 3;
    if (!template)
        return 0;
    uint8_t *scratch = osos_import_alloc(CORE_CLONE_SCRATCH_BYTES);
    if (!scratch)
        return 0;
    core_set_source(s->id + 2, s->id + 2, 1);
    struct layout_clone c = {RES_Settings_Brightness_Screen_Default,
                             s->id + 1,
                             RES_StatusBar_Title_Text,
                             s->id + 2,
                             0,
                             RES_Settings_Brightness_Template,
                             template,
                             views,
                             0};
    int built = core_clone_layout(&c, &next, scratch, CORE_CLONE_SCRATCH_BYTES) &&
                next <= CORE_SCREEN_ROWS(s);
    const struct screen *d = s->declaration;
    int full = d->kind == RV_SCREEN_KIND_CANVAS && d->canvas.full_screen;
    int reveals = d->transition == RV_TRANSITION_REVEAL && !full;
    struct core_layout_entry bare = {RES_Settings_Brightness_Screen_Default,
                                     s->id + CORE_REVEAL_LAYOUT};
    struct core_layout_entry more[2] = {
        {RES_Settings_Brightness_Screen_Default, s->id + CORE_CANVAS_SECOND}, bare};
    int canvas = d->kind == RV_SCREEN_KIND_CANVAS;
    uint32_t second = canvas ? core_canvas_template(1) : 0;
    if (built && canvas) {
        struct view_sources sources = {second + 1, views->source, 1};
        uint32_t clones = more[0].clone + 1;
        c.layout = more[0].clone;
        c.to = second;
        c.extra = &sources;
        built = second &&
                core_clone_layout(&c, &clones, scratch, CORE_CLONE_SCRATCH_BYTES) &&
                clones <= s->id + CORE_CANVAS_SECOND_LIST &&
                add_fixed(s->id + 1, template, s->id + CORE_CANVAS_FIXED,
                          views->source + 1, scratch) &&
                add_fixed(more[0].clone, second, s->id + CORE_CANVAS_FIXED,
                          views->source + 1, scratch) &&
                (!full || clone_bare(more[0].clone, more[0].clone,
                                     s->id + CORE_CANVAS_SECOND_LIST, 0, scratch));
        set(Resource_SEVT, more[0].clone, events, event_bytes);
    }
    if (built && full) {
        built = clone_bare(s->id + 1, s->id + 1, bare.clone + 1, 0, scratch);
    } else if (built && reveals) {
        core_clone_set_style(s->id + 1, template, InstanceStyle_StillLayer2,
                             InstanceStyle_StillLayer2);
        built = clone_bare(s->id + 1, bare.clone, bare.clone + 1, 1, scratch);
        set(Resource_SEVT, bare.clone, events, event_bytes);
    }
    if (built) {
        uint32_t none = 0;
        set(Resource_SEVT, s->id + 1, events, event_bytes);
        built = core_clone_screen(
            s->id, s->id + 1, RES_Settings_Legal_Screen, RES_Settings_Brightness_Screen,
            RES_Settings_Brightness_Screen, canvas ? more : &bare,
            (uint32_t)(canvas + reveals), &none, 4, scratch, CORE_CLONE_SCRATCH_BYTES);
    }
    if (built && reveals)
        set_kind(s->id, bare.clone, LayoutKind_CoverFlow);
    osos_import_free(scratch);
    return built;
}

static void reveal_layout(uint32_t screen, uint32_t layout, uint32_t template, int over_menu)
{
    set_kind(screen, layout, over_menu ? LayoutKind_CoverFlow : LayoutKind_FullScreen);
    int16_t still = over_menu ? InstanceStyle_StillLayer2 : -1;
    core_clone_set_style(layout, template, still, still);
    /* Cover Flow's bar has no style for Cover Flow's kind and takes its kind-0 one. */
    core_clone_set_style(layout, RES_StatusBar_Template,
                         over_menu ? core_templates_enter_style(
                                         RES_NowPlaying_StatusBarWhite_Template, 0)
                                   : -1,
                         -1);
}

void core_clone_reveal(uint32_t screen, uint32_t template, int over_menu)
{
    reveal_layout(screen, screen + 1, template, over_menu);
    if (template != core_template(CORE_TEMPLATE_SLIDER))
        reveal_layout(screen, screen + CORE_CANVAS_SECOND, core_canvas_template(1), over_menu);
}

void core_clone_canvas_kind(uint32_t screen, uint32_t kind)
{
    set_kind(screen, screen + 1, kind);
    set_kind(screen, screen + CORE_CANVAS_SECOND, kind);
}

/* The stock layout's events: Select pops, as on the Brightness page. */
int core_clone_slider(struct core_screen *s)
{
    uint32_t rows = CORE_SCREEN_ROWS(s), bytes,
             template = core_template(CORE_TEMPLATE_SLIDER);
    const void *events =
        stock(Resource_SEVT, RES_Settings_Brightness_Screen_Default, &bytes);
    struct view_sources views = {template + 1, rows, 2};
    if (!events)
        return 0;
    core_set_source(rows, rows, 1);
    core_set_source(rows + 1, rows + 1, 1);
    return clone_brightness(s, template, &views, events, bytes);
}

/* A canvas's screen: the Brightness layout with the canvas template in the
 * bar's place, Menu popping and held Menu going to the main menu; the canvas
 * controller class (canvas.c) sees every other key first. The template's view
 * and that of the fixed rows bind to the screen's own sources. */
int core_clone_canvas(struct core_screen *s)
{
    uint32_t template = core_template(CORE_TEMPLATE_CANVAS);
    struct core_writer measure = {NULL, 0};
    core_clone_layout_events(&measure);
    uint8_t *events = template ? osos_import_alloc(measure.at) : NULL;
    if (!events)
        return 0;
    struct core_writer w = {events, 0};
    core_clone_layout_events(&w);
    uint32_t rows = CORE_SCREEN_ROWS(s);
    struct view_sources views = {template + 1, rows, 1};
    core_set_source(rows, rows, 1);
    core_set_source(rows + 1, rows + 1, 1);
    int built = clone_brightness(s, template, &views, events, w.at);
    osos_import_free(events);
    if (!built)
        return 0;
    set(Resource_SCST, s->id, CORE_CANVAS_FACTORY, sizeof CORE_CANVAS_FACTORY - 1);
    return 1;
}

/* Ids of a dialog: id screen, +1 layout, +2 title, +3.. layout clones, +7 the
 * dialog VLyt, +8 the message's source, +9 the detail's, +10 the buttons', +11..
 * a property per button. The stock EU Volume Limit question with its VLyt's
 * sources replaced and the stock controller class, events and screen events;
 * dialog.c gives the controller Select. The option bar draws one label per
 * entry of its source. */
int core_clone_dialog(struct core_screen *s)
{
    uint32_t next = s->id + 3, layout = s->id + 7, rows = CORE_SCREEN_ROWS(s), bytes,
             event_bytes;
    uint32_t count = s->declaration->dialog.count;
    const uint32_t notice = RES_SettingsMenus_DialogNotice_EULimitConfirmation_Layout;
    const void *vlyt = stock(Resource_VLyt, notice, &bytes);
    const void *tevt = stock(Resource_TEVT, notice, &event_bytes);
    if (!vlyt || !tevt || bytes > CORE_CLONE_SCRATCH_BYTES)
        return 0;
    uint8_t *scratch = osos_import_alloc(CORE_CLONE_SCRATCH_BYTES);
    if (!scratch)
        return 0;
    core_set_source(s->id + 2, s->id + 2, 1);
    core_set_source(rows, rows, 1);
    core_set_source(rows + 1, rows + 1, 1);
    struct core_writer w = {scratch, 0};
    core_write_word(&w, count);
    for (uint32_t i = 0; i < count; i++) {
        uint32_t b = core_write_block_begin(&w, Resource_SORC);
        core_write_word(&w, Service_Settings);
        core_write_word(&w, rows + 3 + i);
        core_write_word(&w, SourceDestination_Title);
        core_write_block_end(&w, b);
    }
    set(Resource_SORC, rows + 2, scratch, w.at);
    /* The message, detail and option bar views take the three sources in that
     * order. */
    static const struct layout_clone none;
    struct view_sources views = {RES_DialogNotice_View, rows, 3};
    w.at = 0;
    core_rebind_views(&w, vlyt, &none, &views, 0);
    set(Resource_VLyt, layout, scratch, w.at);
    set(Resource_TEVT, layout, tevt, event_bytes);
    struct layout_clone c = {RES_SettingsMenus_EUVolume_Confirmation_Screen_Default,
                             s->id + 1,
                             RES_StatusBarWhite_Text,
                             s->id + 2,
                             0,
                             RES_SettingsMenus_DialogNotice_Template,
                             RES_SettingsMenus_DialogNotice_Template,
                             NULL,
                             layout};
    int built = core_clone_layout(&c, &next, scratch, CORE_CLONE_SCRATCH_BYTES) &&
                next <= layout;
    const void *events =
        stock(Resource_SEVT, RES_SettingsMenus_EUVolume_Confirmation_Screen_Default,
              &event_bytes);
    const void *cevt =
        stock(Resource_CEVT, RES_SettingsMenus_EUVolume_Confirmation_Screen, &bytes);
    if (built && events && cevt) {
        set(Resource_SEVT, s->id + 1, events, event_bytes);
        built = core_clone_screen(
            s->id, s->id + 1, RES_SettingsMenus_EUVolume_Confirmation_Screen,
            RES_SettingsMenus_EUVolume_Confirmation_Screen, 0, NULL, 0, cevt, bytes,
            scratch, CORE_CLONE_SCRATCH_BYTES);
    } else {
        built = 0;
    }
    osos_import_free(scratch);
    return built;
}

/* One view of the disk-mode view layout as a progress screen shows it:
 * `visible` 0 or 1 replaces the view's ViewOption_Visible, -1 keeps it;
 * `source` replaces or adds its SORC option, 0 keeps the stock binding. */
static void rewrite_view(struct core_writer *w, const struct core_block *view,
                         int visible, uint32_t source)
{
    uint32_t count = core_blocks_count(view->data), has_source = 0;
    struct core_block option;
    for (uint32_t o = 0; core_block_at(view->data, o, &option); o++)
        has_source |= option.kind == Resource_SORC;
    uint32_t begin = core_write_block_begin(w, view->kind);
    core_write_word(w, count + (source && !has_source));
    for (uint32_t o = 0; core_block_at(view->data, o, &option); o++) {
        uint32_t b = core_write_block_begin(w, option.kind);
        if (option.kind == ViewOption_Visible && visible >= 0)
            core_write_word(w, (uint32_t)visible);
        else if (option.kind == Resource_SORC && source)
            core_write_word(w, source);
        else
            core_write_bytes(w, option.data, option.bytes);
        core_write_block_end(w, b);
    }
    if (source && !has_source) {
        uint32_t b = core_write_block_begin(w, Resource_SORC);
        core_write_word(w, source);
        core_write_block_end(w, b);
    }
    core_write_block_end(w, begin);
}

/* One layout of a progress screen at `layout`, its clones from `next` up to
 * its view layout at `views`: the stock disk-mode Loading layout, its view
 * layout with the sync arrows in place of the eject icon, the lines on the
 * runtime's sources and the detail line or the bar, which share a place. The
 * sync arrows keep Apple's binding to DiskModeProperty_SyncArrows. A status
 * screen starts from the Connected layout: its icon takes the runtime's
 * bitmap source and the sync icons hide. */
static int progress_layout(struct core_screen *s, const void *vlyt, uint32_t layout,
                           uint32_t next, uint32_t views, int bar, uint8_t *scratch)
{
    uint32_t rows = CORE_SCREEN_ROWS(s), none = 0;
    int status = s->declaration->kind == RV_SCREEN_KIND_STATUS;
    struct core_writer w = {scratch, 0};
    struct core_block view;
    core_write_word(&w, core_blocks_count(vlyt));
    for (uint32_t i = 0; core_block_at(vlyt, i, &view); i++) {
        int visible = -1;
        uint32_t source = 0;
        if (status && view.kind == RES_DiskMode_ConnectedIcon_Image)
            source = s->id + CORE_STATUS_ICON;
        else if (status && (view.kind == RES_DiskMode_SyncIcon_Image ||
                            view.kind == RES_DiskMode_SyncArrows_Image))
            visible = 0;
        else if (view.kind == RES_DiskMode_SyncArrows_Image)
            visible = 1;
        else if (view.kind == RES_DiskMode_DisconnectIcon_Image)
            visible = 0;
        else if (view.kind == RES_DiskMode_Text1)
            source = rows;
        else if (view.kind == RES_DiskMode_Text2)
            visible = !bar, source = rows + 1;
        else if (view.kind == RES_DiskMode_Progress_View)
            visible = bar, source = rows + 2;
        rewrite_view(&w, &view, visible, source);
    }
    set(Resource_VLyt, views, scratch, w.at);
    set(Resource_TEVT, views, &none, 4);
    set(Resource_SEVT, layout, &none, 4);
    struct layout_clone c = {status ? RES_DiskMode_ScreenLayout_Connected
                                    : RES_DiskMode_ScreenLayout_Loading,
                             layout,
                             RES_StatusBar_Title_Text,
                             s->id + 2,
                             0,
                             RES_DiskMode_View,
                             RES_DiskMode_View,
                             NULL,
                             views};
    return core_clone_layout(&c, &next, scratch, CORE_CLONE_SCRATCH_BYTES) &&
           next <= views;
}

/* Apple's disk-mode layouts bind the icon and the bar only through their
 * views' descriptors, once at UI start, and every layout shares those views.
 * A progress or status screen binds them to its own sources, so the Connected
 * and Loading view layouts bind the stock sources again on each show. */
static int bind_stock_sources(uint8_t *scratch)
{
    static uint8_t bound;
    static const uint32_t binds[2][3] = {
        {RES_DiskMode_View_Connected, RES_DiskMode_ConnectedIcon_Image,
         RES_DiskMode_ConnectedIcon_Source},
        {RES_DiskMode_View_Loading, RES_DiskMode_Progress_View,
         RES_DiskMode_Progress_Source},
    };
    for (uint32_t i = 0; i < 2 && !bound; i++) {
        uint32_t bytes;
        const void *vlyt = stock(Resource_VLyt, binds[i][0], &bytes);
        if (!vlyt || bytes + 12 > CORE_CLONE_SCRATCH_BYTES)
            return 0;
        struct core_writer w = {scratch, 0};
        struct core_block view;
        core_write_word(&w, core_blocks_count(vlyt));
        for (uint32_t v = 0; core_block_at(vlyt, v, &view); v++)
            rewrite_view(&w, &view, -1, view.kind == binds[i][1] ? binds[i][2] : 0);
        set(Resource_VLyt, binds[i][0], scratch, w.at);
    }
    bound = 1;
    return 1;
}

/* Ids of a progress screen: id screen, +1 its layout, +2 title, +3.. layout
 * clones, +7 the view layout, +8 the message's source, +9 the detail's, +10
 * the bar's, and with both a detail and a bar +11 the bar's layout, +12..
 * its clones, +16 its view layout, +17 a status screen's icon. The first
 * layout shows the detail line when there is one. Over a plain resource
 * screen controller whose event slot progress.c replaces. */
int core_clone_progress(struct core_screen *s)
{
    uint32_t rows = CORE_SCREEN_ROWS(s), bytes, none = 0;
    const struct screen *d = s->declaration;
    int status = d->kind == RV_SCREEN_KIND_STATUS;
    uint8_t *scratch = osos_import_alloc(CORE_CLONE_SCRATCH_BYTES);
    if (!scratch)
        return 0;
    const void *vlyt =
        bind_stock_sources(scratch)
            ? stock(Resource_VLyt,
                    status ? RES_DiskMode_View_Connected : RES_DiskMode_View_Loading,
                    &bytes)
            : NULL;
    /* room for the three SORC options rewrite_view may add, 12 bytes each */
    if (!vlyt || bytes + 3 * 12 > CORE_CLONE_SCRATCH_BYTES) {
        osos_import_free(scratch);
        return 0;
    }
    core_set_source(s->id + 2, s->id + 2, 1);
    for (uint32_t i = 0; i < 3; i++)
        core_set_source(rows + i, rows + i, 1);
    if (status)
        core_set_source(s->id + CORE_STATUS_ICON, s->id + CORE_STATUS_ICON, 1);
    int built = progress_layout(s, vlyt, s->id + 1, s->id + 3, s->id + 7,
                                d->progress.bar && !CORE_PROGRESS_DETAIL(d), scratch);
    /* The screen lists the bar's layout too, or switching to it aborts. */
    struct core_layout_entry bar = {status ? RES_DiskMode_ScreenLayout_Connected
                                           : RES_DiskMode_ScreenLayout_Loading,
                                    s->id + CORE_PROGRESS_BAR_LAYOUT};
    uint32_t switches = CORE_PROGRESS_DETAIL(d) && d->progress.bar;
    if (built && switches)
        built = progress_layout(s, vlyt, bar.clone, bar.clone + 1, bar.clone + 5, 1,
                                scratch);
    if (built)
        built =
            core_clone_screen(s->id, s->id + 1, RES_Settings_Legal_Screen,
                              RES_DiskMode_Screen, RES_DiskMode_Screen, &bar, switches,
                              &none, 4, scratch, CORE_CLONE_SCRATCH_BYTES);
    osos_import_free(scratch);
    return built;
}

/* Ids of a stock screen: id screen, +1 layout, +2 title, +3.. layout clones. The
 * stock screen's controller class, list binding and events over a layout clone
 * whose title is the extension's; the stock layout's events are stored under the
 * clone, as the controller's handlers are bound by layout id. */
int core_clone_stock(struct core_screen *s)
{
    /* From RV_STOCK_SCREEN_GAMES on. */
    static const struct {
        uint32_t screen, layout, title_view;
    } stocks[] = {
        {RES_Games_Menu_Screen, RES_Games_Menu_Layout,
                                   RES_StatusBarWhite_Text},
    };

    uint32_t which = s->declaration->stock.screen - RV_STOCK_SCREEN_GAMES, next = s->id + 3, event_bytes,
             cevt_bytes;
    if (which >= sizeof stocks / sizeof stocks[0])
        return 0;
    const void *events = stock(Resource_SEVT, stocks[which].layout, &event_bytes);
    const void *cevt = stock(Resource_CEVT, stocks[which].screen, &cevt_bytes);
    if (!events || !cevt)
        return 0;
    uint8_t *scratch = osos_import_alloc(CORE_CLONE_SCRATCH_BYTES);
    if (!scratch)
        return 0;
    core_set_source(s->id + 2, s->id + 2, 1);
    struct layout_clone c = {stocks[which].layout,
                             s->id + 1,
                             stocks[which].title_view,
                             s->id + 2,
                             0,
                             0,
                             0,
                             NULL,
                             0};
    int built = core_clone_layout(&c, &next, scratch, CORE_CLONE_SCRATCH_BYTES) &&
                next <= CORE_SCREEN_ROWS(s);
    if (built) {
        set(Resource_SEVT, s->id + 1, events, event_bytes);
        built = core_clone_screen(s->id, s->id + 1, stocks[which].screen,
                                  stocks[which].screen, 0, NULL, 0, cevt, cevt_bytes,
                                  scratch, CORE_CLONE_SCRATCH_BYTES);
    }
    osos_import_free(scratch);
    return built;
}
