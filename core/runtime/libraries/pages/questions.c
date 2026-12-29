/* SPDX-License-Identifier: GPL-3.0-only */

/* Apple's questions as pages. All use one template. Its texts are a layout with a block
 * of sources for each view: the message, the detail and the button bar. */

#include "apple.h"

/* The texts of a question: a layout with one block for each view. */
static u32 question_in(const void *views, const uint8_t *instance, void *argument)
{
    (void)views;
    (void)argument;
    return core_word_at(instance, SsinInstance_template) ==
                   RES_SettingsMenus_DialogNotice_Template
               ? core_word_at(instance, SsinInstance_layout_events_id)
               : 0;
}

int page_question_fits(void *controller)
{
    return apple_in_layout(apple_layout(controller), question_in, NULL) != 0;
}

static u32 question_text(const struct frame *f, u32 view)
{
    void *c = f->stock_controller;
    const void *texts =
        c ? apple_resource(Resource_VLyt,
                           apple_in_layout(apple_layout(c), question_in, NULL))
          : NULL;
    struct core_block b;
    for (u32 i = 0; texts && i < core_blocks_count(texts); i++)
        if (core_block_at(texts, i, &b) && b.kind == view)
            return apple_source_of(&b);
    return 0;
}

static const char *question_message(const struct context *ctx)
{
    u32 sorc = question_text(apple_frame(ctx), RES_DialogNotice_View);
    return sorc ? apple_text(sorc, SourceDestination_Title, -1) : NULL;
}

static const char *question_detail(const struct context *ctx)
{
    u32 sorc = question_text(apple_frame(ctx), RES_DialogNotice_DetailView);
    return sorc ? apple_text(sorc, SourceDestination_Title, -1) : NULL;
}

/* The sources of the buttons follow each other in one table. */
u32 apple_buttons(u32 sorc, u32 index, struct source *out)
{
    const void *all = sorc ? apple_resource(Resource_SORC, sorc) : NULL;
    struct core_block b;
    u32 n = 0;
    for (u32 i = 0; all && i < core_blocks_count(all); i++)
        if (core_block_at(all, i, &b) && b.bytes >= 12 &&
            core_word_at(b.data, SourceBinding_destination) ==
                SourceDestination_Title &&
            n++ == index && out)
            *out = (struct source){core_word_at(b.data, SourceBinding_service),
                                   core_word_at(b.data, SourceBinding_property)};
    return n;
}

static u32 buttons(const struct frame *f, u32 index, struct source *out)
{
    return apple_buttons(f->page == &page_apple_alarm
                             ? page_alarm_buttons(f)
                             : question_text(f, RES_DialogNotice_SettingsOptions),
                         index, out);
}

u32 page_question_count(const struct frame *f)
{
    return buttons(f, 0, NULL);
}

const char *page_question_button(const struct frame *f, u32 index)
{
    struct source s = {0, 0};
    buttons(f, index, &s);
    if (f->page == &page_apple_alarm)
        page_alarm_read(f, index);
    void *plain = s.service ? apple_service(s.service, Interface_Model) : NULL;
    return plain ? NATIVE_CALL(ResourceService_GetString)(plain, s.property) : NULL;
}

static int choose_button(struct frame *f, void *argument)
{
    (void)argument;
    return page_run_event(f->stock_controller, NULL, 1) == RV_OK ||
           page_run_event(f->stock_controller, "chosen", 1) == RV_OK;
}

static int question_chosen(const struct context *ctx, u32 index)
{
    struct frame *f = apple_frame(ctx);
    if (!f->stock_controller)
        return 1;
    f->selected = index;
    apple_answer(f, choose_button, NULL);
    return 0;
}

const struct screen page_apple_question = {
    .id = "question",
    .title_text = apple_title,
    .kind = RV_SCREEN_KIND_DIALOG,
    .opened = apple_opened,
    .closed = apple_closed,
    .dialog = {.message_text = question_message,
               .detail_text = question_detail,
               .chosen = question_chosen},
};
