/* SPDX-License-Identifier: GPL-3.0-only */
#include "rv_menus.h"
#include "rv_canvas.h"
#include "rv_ui.h"

enum { MODE = 1, LEVEL, FLAGS, SWITCH, PLAYING, RANGE };
/* Every text is a key of translations/en.toml; the track names are data. */
static const rv_text_id labels[] = {RV_TEXT(choices, first), RV_TEXT(choices, second),
                                    RV_TEXT(choices, third)};
static const rv_text_id levels[] = {RV_TEXT(levels, minimum), RV_TEXT(levels, low),
                                    RV_TEXT(levels, medium), RV_TEXT(levels, high),
                                    RV_TEXT(levels, maximum)};
static const char *const tracks[] = {
    "Morning", "Daybreak", "Horizon",  "Sunlight", "Midday",   "Afternoon",
    "Evening", "Dusk",     "Twilight", "Night",    "Midnight", "First Light"};
static const rv_text_id paragraphs[] = {
    RV_TEXT(paragraphs, short), RV_TEXT(paragraphs, long),  RV_TEXT(paragraphs, accents),
    RV_TEXT(paragraphs, more),  RV_TEXT(paragraphs, album), RV_TEXT(paragraphs, end)};

static void toggle(const struct rv_context *ctx)
{
    rv_setting_int_set(ctx->self, SWITCH, !rv_setting_int_get(ctx->self, SWITCH));
    rv_ui_refresh(ctx->self, NULL);
}

static const char *status(const struct rv_context *ctx)
{
    return rv_text(ctx->self, rv_setting_int_get(ctx->self, SWITCH)
                                  ? RV_TEXT(switch_on)
                                  : RV_TEXT(switch_off));
}

static int is_on(const struct rv_context *ctx)
{
    return rv_setting_int_get(ctx->self, SWITCH) != 0;
}

static uint32_t count(const struct rv_context *ctx)
{
    (void)ctx;
    return RV_COUNT(tracks);
}

static uint32_t empty_count(const struct rv_context *ctx)
{
    (void)ctx;
    return 0;
}

static uint32_t initial(const struct rv_context *ctx)
{
    return rv_setting_int_get(ctx->self, PLAYING);
}

static enum rv_row_status playing(const struct rv_context *ctx, uint32_t index)
{
    return index == initial(ctx) ? RV_ROW_STATUS_PLAYING : RV_ROW_STATUS_NONE;
}

static const char *row(const struct rv_context *ctx, uint32_t index,
                       const char **detail)
{
    (void)ctx;
    *detail = index % 2 ? "Disc 2" : "Disc 1";
    return tracks[index];
}

static int select_track(const struct rv_context *ctx, uint32_t index)
{
    rv_setting_int_set(ctx->self, PLAYING, index);
    rv_ui_refresh(ctx->self, NULL);
    return 0;
}

static const char *track_name(const struct rv_context *ctx)
{
    return tracks[initial(ctx)];
}

static const struct rv_row track_detail[] = {RV_ROW_INFO(RV_TEXT(track), track_name)};

static int open_track(const struct rv_context *ctx, uint32_t index)
{
    select_track(ctx, index);
    rv_ui_push(ctx->self, "track", NULL);
    return 0;
}

static void draw(const struct rv_context *ctx, int w, int h)
{
    rv_color fg = rv_gfx_color(RV_COLOR_ROLE_TEXT);
    rv_color bg = rv_gfx_color(RV_COLOR_ROLE_BACKGROUND);
    int level = rv_setting_int_get(ctx->self, LEVEL);
    rv_gfx_fill(&(struct rv_rect){0, 0, w, h}, bg);
    rv_gfx_text(8, 4, RV_FONT_LARGE, fg, rv_text(ctx->self, RV_TEXT(canvas, title)));
    rv_gfx_row(34, w, rv_text(ctx->self, RV_TEXT(canvas, selection_bar)),
               rv_text(ctx->self, levels[level]), 1);
    for (int i = 0; i < RV_COLOR_ROLE_COUNT; i++) {
        int left = i * w / RV_COLOR_ROLE_COUNT;
        int right = (i + 1) * w / RV_COLOR_ROLE_COUNT;
        rv_gfx_fill(&(struct rv_rect){left, 65, right - left, 17}, rv_gfx_color(i));
    }
    rv_gfx_paragraph(
        8, 90, w - 16, RV_FONT_TEXT, fg,
        rv_text(ctx->self, RV_TEXT(canvas, help)), 3);
    rv_gfx_selection_bar(
        &(struct rv_rect){8, h - 52, (w - 16) * (level + 1) / RV_COUNT(levels), 8}, 0);
    rv_gfx_text_in(&(struct rv_rect){8, h - 36, w - 16, 30}, RV_FONT_TITLE, fg, status(ctx),
               RV_ALIGN_CENTER);
}

static int input(const struct rv_context *ctx, const struct rv_input *event)
{
    if (event->kind == RV_INPUT_KIND_WHEEL) {
        int level = rv_canvas_step(rv_setting_int_get(ctx->self, LEVEL), event->delta,
                                   RV_COUNT(levels) - 1);
        rv_setting_int_set(ctx->self, LEVEL, level);
        rv_ui_refresh(ctx->self, NULL);
        return 1;
    }
    if (event->kind == RV_INPUT_KIND_RELEASE && event->button == RV_BUTTON_CENTER) {
        toggle(ctx);
        return 1;
    }
    return 0;
}

static const struct rv_setting settings[] = {
    RV_SETTING_CHOICE(MODE, RV_TEXT(choice), 1, labels),
    RV_SETTING_SLIDER(LEVEL, RV_TEXT(slider), 2, levels),
    RV_SETTING_RANGE(RANGE, RV_TEXT(range), 0, -12, 12, 1),
    RV_SETTING_MULTI_CHOICE(FLAGS, RV_TEXT(multiple_choice), 5, labels),
    RV_SETTING_BOOL(SWITCH, RV_TEXT(switch), 0),
    RV_SETTING_INT(PLAYING, RV_TEXT(current_track), 2, 0, RV_COUNT(tracks) - 1),
};
static const struct rv_row home[] = {
    RV_ROW_PUSH(RV_TEXT(pickers), "pickers"),
    RV_ROW_PUSH(RV_TEXT(lists_and_rows), "lists"),
    RV_ROW_PUSH(RV_TEXT(text_page), "text"),
    RV_ROW_PUSH(RV_TEXT(drawing_canvas), "canvas"),
    RV_ROW_PUSH(RV_TEXT(full_screen_canvas), "full_screen"),
    RV_ROW_PUSH(RV_TEXT(stock_games), "games"),
    RV_ROW_PUSH(RV_TEXT(dialog, label), "dialog"),
    RV_ROW_PUSH(RV_TEXT(progress, label), "progress"),
};
static const struct rv_pane panes[] = {
    {.caption = RV_TEXT(panes, pickers), .bitmap = RV_BITMAP("info")},
    {.caption = RV_TEXT(panes, lists)},
    {.caption = RV_TEXT(panes, text)},
    {.caption_text = status},
    {.caption = RV_TEXT(panes, full_screen)},
    {.caption = RV_TEXT(panes, games)},
    {.caption = RV_TEXT(panes, dialog)},
    {.caption = RV_TEXT(panes, progress)}};
_Static_assert(RV_COUNT(home) == RV_COUNT(panes), "one pane per row");
static const struct rv_row pickers[] = {
    RV_ROW_PUSH(RV_TEXT(split_choice), "split"),
    RV_ROW_PUSH(RV_TEXT(full_choice), "full"),
    RV_ROW_SETTING(RV_TEXT(multiple_choice), FLAGS),
    RV_ROW_SETTING(RV_TEXT(slider), LEVEL),
    RV_ROW_SETTING(RV_TEXT(range), RANGE),
    RV_ROW_SETTING(RV_TEXT(switch), SWITCH),
    RV_ROW_ACTION(RV_TEXT(toggle_switch), toggle),
    RV_ROW_INFO(RV_TEXT(switch_state), status),
};
static const struct rv_row lists[] = {
    RV_ROW_PUSH(RV_TEXT(beside_detail), "beside"),
    RV_ROW_PUSH(RV_TEXT(below_detail), "below"),
    RV_ROW_PUSH(RV_TEXT(submenu_detail), "submenu"),
    RV_ROW_PUSH(RV_TEXT(empty_list), "empty"),
};
static const rv_text_id buttons[] = {RV_TEXT(dialog, yes), RV_TEXT(dialog, maybe),
                                     RV_TEXT(dialog, no)};

/* Each ask is a step: the first 8 report no maximum, which shows the detail
 * line, then the bar fills over 40, and again. */
static void progress_bar(const struct rv_context *ctx, uint32_t *value,
                         uint32_t *maximum)
{
    static uint32_t step;
    (void)ctx;
    uint32_t at = step++ % 48;
    *value = at < 8 ? 0 : at - 8;
    *maximum = at < 8 ? 0 : 40;
}

static int progress_cancel(const struct rv_context *ctx)
{
    (void)ctx;
    return 1;
}

static const struct rv_context_row context[] = {
    RV_CONTEXT_ROW(RV_ROW_ACTION(RV_TEXT(toggle_switch), toggle)),
    RV_CONTEXT_ROW(RV_ROW_PUSH(RV_TEXT(read_text), "text"), .available = is_on),
};
static const struct rv_screen screens[] = {
    RV_SCREEN_LIST_PANES("home", RV_TEXT(menu_test), home, panes, .layout = RV_LAYOUT_SPLIT,
                         RV_SCREEN_CONTEXT(context)),
    RV_SCREEN_LIST("pickers", RV_TEXT(pickers), pickers, .layout = RV_LAYOUT_FULL,
                   RV_SCREEN_CONTEXT(context)),
    RV_SCREEN_LIST("lists", RV_TEXT(lists_and_rows), lists, .layout = RV_LAYOUT_SPLIT,
                   .caption = RV_TEXT(dynamic_lists), .bitmap = RV_BITMAP("info")),
    RV_SCREEN_CHOICE("split", RV_TEXT(split_choice), MODE, labels, .layout = RV_LAYOUT_SPLIT,
                     .bitmap = RV_BITMAP("info")),
    RV_SCREEN_CHOICE("full", RV_TEXT(full_choice), MODE, labels, .layout = RV_LAYOUT_FULL),
    RV_SCREEN_DYNAMIC_LIST("beside", RV_TEXT(beside_detail), count, row,
                           .dynamic.select = select_track, .dynamic.initial = initial,
                           .dynamic.status = playing, .layout = RV_LAYOUT_SPLIT,
                           .caption = RV_TEXT(select_track), RV_SCREEN_CONTEXT(context)),
    RV_SCREEN_DYNAMIC_LIST("below", RV_TEXT(below_detail), count, row,
                           .dynamic.select = select_track, .dynamic.initial = initial,
                           .dynamic.status = playing, .dynamic.detail = RV_DETAIL_BELOW,
                           .layout = RV_LAYOUT_FULL),
    RV_SCREEN_DYNAMIC_LIST(
        "submenu", RV_TEXT(submenu_detail), count, row, .dynamic.select = open_track,
        .dynamic.initial = initial, .dynamic.status = playing,
        .dynamic.detail = RV_DETAIL_BELOW_SUBMENU, .layout = RV_LAYOUT_FULL),
    RV_SCREEN_DYNAMIC_LIST("empty", RV_TEXT(empty_list), empty_count, row,
                           .dynamic.empty = RV_TEXT(no_tracks), .layout = RV_LAYOUT_FULL),
    RV_SCREEN_LIST("track", RV_TEXT(track), track_detail, .layout = RV_LAYOUT_FULL),
    RV_SCREEN_TEXT("text", RV_TEXT(text_page), paragraphs),
    RV_SCREEN_CANVAS("canvas", RV_TEXT(drawing_canvas), draw, input),
    RV_SCREEN_CANVAS("full_screen", RV_TEXT(full_screen_canvas), draw, input,
                     .canvas.full_screen = 1),
    RV_SCREEN_STOCK("games", RV_TEXT(games), RV_STOCK_SCREEN_GAMES),
    RV_SCREEN_DIALOG("dialog", RV_TEXT(dialog, label), RV_TEXT(dialog, question),
                     RV_TEXT(dialog, detail), buttons, NULL),
    RV_SCREEN_PROGRESS("progress", RV_TEXT(progress, label), RV_TEXT(progress, message),
                       RV_TEXT(progress, detail),
                       progress_bar, .progress.cancel = progress_cancel),
};
static const struct rv_menu_entry entries[] = {
    RV_MENUS_ENTRY((RV_MENU_BIT(RV_MENU_VIDEO_PLAYLIST_CONTEXT) * 2u - 1) &
                       ~RV_MENU_BIT(RV_MENU_SETTINGS),
                   0, RV_ROW_PUSH(RV_TEXT(menu_test), "home")),
    RV_MENU_ENTRY(
        RV_MENU_SETTINGS, RV_SETTINGS_BRIGHTNESS, RV_ROW_PUSH(RV_TEXT(menu_test), "home"),
        .pane = RV_PANE(.caption = RV_TEXT(gallery), .bitmap = RV_BITMAP("info"))),
};
RV_DESCRIPTOR(extension, RV_SETTINGS(settings), RV_SCREENS(screens),
              RV_ENTRIES(entries));

const struct rv_descriptor *rv_module_entry(rv_extension_handle self)
{
    (void)self;
    return &extension;
}
