/* SPDX-License-Identifier: GPL-3.0-only */

/* Apple's title bar on a full-screen canvas (rv_gfx_title_bar).
 *
 * The bar takes its pictures from Apple's resources, so a theme changes it too. The
 * places are those of Apple's templates: the parts stand PART_GAP apart from the right
 * edge on, and a part without a picture keeps its gap. The black bar has its title in
 * the middle and its lock at the left edge.
 *
 * Apple's views redraw on a Model_Notify of what they show. The library listens there
 * from the first bar on and redraws the bar of the canvas in front. */

#include "runtime/internal.h"
#include "runtime/hooks/core_sites.h"
#include "runtime/ui/pages.h"
#include "runtime/ui/screens.h"
#include "osos.h"
#include "osos-2.0.5.h"
#include "rv_api.h"

enum {
    SCREEN_WIDTH = 320,
    PART_GAP = 5,
    TITLE_LEFT = 6,
    TITLE_GAP = 6, /* to the lock */
    LOCK_TOP = 2,
    DARK_ROWS = 24, /* RES_NowPlaying_StatusBar_Image: it fades out below the bar */
    CHARGED = 3,    /* App_GetChargeState: on external power and full */
    TITLE_BYTES = 128,
};

static uint8_t bound, moved;
static const struct frame *shown; /* the canvas that drew the last bar */
static int32_t rows;              /* of that bar */

static const struct {
    uint32_t background, battery, charge, plug, play_state, lock, title;
    rv_color text, shadow; /* the shadow lies one pixel lower. 0: none */
    uint8_t title_top, battery_top, play_state_top;
} styles[] = {
    [RV_TITLE_BAR_LIGHT] = {RES_StatusBarWhite_Background_Image,
                            RES_StatusBarWhite_Battery_Image_0,
                            RES_StatusBarWhite_Battery_Image_Charge,
                            RES_StatusBarWhite_Battery_Image_Plug,
                            Property_PlayStateWhite, PowerProperty_LockWhite,
                            RES_StatusBarWhite_Text, 0xff000000, 0xffdddddd, 2, 3, 2},
    [RV_TITLE_BAR_DARK] = {RES_NowPlaying_StatusBar_Image,
                           RES_StatusBarBlack_Battery_Image_0,
                           RES_StatusBarBlack_Battery_Image_Charge,
                           RES_StatusBarBlack_Battery_Image_Plug,
                           Property_PlayStateBlack, PowerProperty_LockBlack,
                           RES_StatusBar_Title_Text, 0xffd3d3d3, 0, 4, 4, 3},
};

_Static_assert(RES_StatusBarWhite_Battery_Image_22 ==
                       RES_StatusBarWhite_Battery_Image_0 + PowerStatusChild_LevelMax &&
                   RES_StatusBarBlack_Battery_Image_22 ==
                       RES_StatusBarBlack_Battery_Image_0 + PowerStatusChild_LevelMax,
               "the battery pictures follow each other");

static void redraw(void)
{
    moved = 0;
    if (shown && shown == rvx_shown() && !shown->covered)
        rvx_invalidate((const int32_t[]){0, 0, rows, SCREEN_WIDTH});
}

static u32 on_notify(void *model, u32 type, u32 property, const void *next)
{
    u32 result = rvx_next(next, (u32)model, type, property, 0, 0, 0);
    int ours =
        property == AppProperty_PowerStatus ||
        (type == Property_Drawable &&
         (property == Property_PlayStateWhite || property == Property_PlayStateBlack ||
          property == PowerProperty_LockWhite || property == PowerProperty_LockBlack));
    if (ours && shown && !moved) {
        moved = 1;
        rvx_post_core(RVX_CORE_POST_TITLE_BAR, redraw);
    }
    return result;
}

static const struct rvx_hook notify = {RV_CORE_SITE_Model_Notify_entry, (u32)on_notify,
                                       0, RV_HOOK_MODE_FILTER, 0};

static void *app(void)
{
    return *(void *const *)ADDR_App;
}

static int picture_width(const void *picture)
{
    const int32_t *bounds = (const int32_t *)((const uint8_t *)picture + BMap_bounds);
    return bounds[3] - bounds[1];
}

/* The picture's left edge when its right one is at `right`; `right` without one. */
static int part(int right, int y, const void *picture)
{
    if (!picture)
        return right;
    int x = right - picture_width(picture);
    rv_gfx_bitmap(x, y, picture);
    return x;
}

static const void *play_state(uint32_t property)
{
    uintptr_t picture = 0;
    void *model = NATIVE_CALL(NowPlayingModel_Get)();
    return model && NATIVE_CALL(NowPlayingModel_GetProperty)(model, Property_Bitmap,
                                                             property, &picture)
               ? (const void *)picture
               : NULL;
}

static const void *lock(uint32_t property)
{
    void *picture = NULL;
    uint8_t *power = NATIVE_CALL(PowerController_Get)();
    return power && NATIVE_CALL(StatusBarLock_GetBitmapProperty)(
                        power + PowerController_model, Property_Bitmap, property,
                        &picture)
               ? picture
               : NULL;
}

/* Battery level and power as the bar shows them; the level is above
 * PowerStatusChild_LevelMax without one. It is the one Apple's last read left:
 * App_GetBatteryLevel reads the battery again and may lower the level by a step. */
static uint32_t power(int *external, int *charged)
{
    void *a = app();
    *external = NATIVE_CALL(App_IsExternalPowerConnected)(a) != 0;
    *charged = *external && NATIVE_CALL(App_GetChargeState)(a) == CHARGED;
    return *(const volatile uint32_t *)(ADDR_BatteryGauge_State + BatteryGauge_level);
}

static int battery(int right, int top, uint32_t first, uint32_t charge, uint32_t plug)
{
    int external, charged;
    uint32_t level = power(&external, &charged);
    if (external)
        level = PowerStatusChild_LevelMax;
    if (level > PowerStatusChild_LevelMax)
        return right;
    int x = part(right, top, (const void *)osos_ui_bitmap(first + level));
    if (external)
        part(right, top, (const void *)osos_ui_bitmap(charged ? plug : charge));
    return x;
}

/* `title` cut at a character to fit `room` with an ellipsis. */
static const char *fitted(const char *title, int room, char out[TITLE_BYTES])
{
    static const char dots[] = "\xe2\x80\xa6";
    if (rv_gfx_measure(RV_FONT_TITLE, title) <= room)
        return title;
    unsigned n = 0;
    while (title[n] && n < TITLE_BYTES - sizeof dots)
        n++;
    for (;;) {
        while (n && ((uint8_t)title[n] & 0xc0) == 0x80)
            n--;
        while (n && title[n - 1] == ' ')
            n--;
        for (unsigned i = 0; i < n; i++)
            out[i] = title[i];
        for (unsigned i = 0; i < sizeof dots; i++)
            out[n + i] = dots[i];
        if (!n || rv_gfx_measure(RV_FONT_TITLE, out) <= room)
            return out;
        n--;
    }
}

/* Over a dark background the shadow fills the gaps in the letters, so a theme with one
 * takes it from Apple's labels. */
static int shadowed(void)
{
    rv_color c = rv_gfx_color(RV_COLOR_ROLE_BACKGROUND);
    return 54 * (c >> 16 & 255) + 183 * (c >> 8 & 255) + 19 * (c & 255) >= 128 * 256;
}

static void draw_title(const char *title, int8_t align, int width, int left, int right,
                       int top, rv_color color, rv_color shadow)
{
    char cut[TITLE_BYTES];
    int room = right - left;
    if (!title || room <= 0)
        return;
    title = fitted(title, room, cut);
    int wide = rv_gfx_measure(RV_FONT_TITLE, title), x = left;
    /* In the middle of the bar, moved as far as the parts beside it ask. */
    if (align == RV_ALIGN_CENTER)
        x = (width - wide) / 2 < right - wide ? (width - wide) / 2 : right - wide;
    if (x < left)
        x = left;
    struct rv_rect box = {(int16_t)x, (int16_t)(top + 1), (int16_t)wide,
                          (int16_t)(RVX_TITLE_BAR - top)};
    if (shadow)
        rv_gfx_text_in(&box, RV_FONT_TITLE, shadow, title, RV_ALIGN_LEFT);
    box.y = (int16_t)top;
    rv_gfx_text_in(&box, RV_FONT_TITLE, color, title, RV_ALIGN_LEFT);
}

void rv_gfx_title_bar(const struct rv_title_bar *bar)
{
    if (!rvx_drawing || !bar || bar->size < sizeof *bar || bar->width <= 0 ||
        bar->style > RV_TITLE_BAR_DARK || !rvx_drawing->screen->canvas.full_screen)
        return;
    if (!bound)
        bound = rvx_bind_core(&notify) == OK;
    int style = bar->style, width = bar->width, own = bar->start || bar->end;
    int32_t height = style == RV_TITLE_BAR_DARK && !own ? DARK_ROWS : RVX_TITLE_BAR;
    /* A canvas that slides out draws too. */
    if (rvx_drawing == rvx_shown()) {
        shown = rvx_drawing;
        rows = height;
    }
    if (rv_gfx_clip()->y >= height)
        return;
    if (own) {
        rv_color start = bar->start ? bar->start : bar->end,
                 end = bar->end ? bar->end : start;
        for (int y = 0; y < RVX_TITLE_BAR; y++)
            rv_gfx_fill(
                &(struct rv_rect){0, (int16_t)y, (int16_t)width, 1},
                rv_gfx_mix(start, end, (uint8_t)(255 * y / (RVX_TITLE_BAR - 1))));
    } else {
        rv_gfx_bitmap_tile(0, 0, width,
                           (const void *)osos_ui_bitmap(styles[style].background));
    }
    int left = TITLE_LEFT, right = width - PART_GAP;
    if (bar->battery)
        right = battery(right, styles[style].battery_top, styles[style].battery,
                        styles[style].charge, styles[style].plug) -
                PART_GAP;
    if (bar->play_state) {
        right = part(right, styles[style].play_state_top,
                     play_state(styles[style].play_state)) -
                PART_GAP;
        const void *picture = lock(styles[style].lock);
        if (style == RV_TITLE_BAR_DARK && bar->align == RV_ALIGN_CENTER) {
            if (picture) {
                left = PART_GAP + picture_width(picture);
                part(left, LOCK_TOP, picture);
                left += TITLE_GAP;
            }
        } else {
            right = part(right, LOCK_TOP, picture);
        }
        right -= TITLE_GAP;
    }
    draw_title(bar->title, bar->align, width, left, right, styles[style].title_top,
               bar->text ? bar->text
                         : rvx_stock_view_text(styles[style].text, styles[style].title),
               own || bar->text || !shadowed() ? 0 : styles[style].shadow);
}

static int idle(void)
{
    return !bound;
}

const struct rvx_library rvx_library __attribute__((used, section(".rvx.overlay"))) = {
    RVX_LIBRARY_MAGIC, rvx_library_exports, NULL, idle, NULL};
