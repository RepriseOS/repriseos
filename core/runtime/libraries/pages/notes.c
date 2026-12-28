/* SPDX-License-Identifier: GPL-3.0-only */

/* Apple's Notes as pages of text. A paragraph ends at a blank line.
 *
 * The notes service has one current note, which a link changes. The page copies its title,
 * text and links as it opens. Apple's controller answers Select and Menu, and only looks
 * for its text view as it becomes active, which it never does here. */

#include "apple.h"

struct note_row {
    uint16_t text, end; /* its copy, and the character of the note after it */
    uint8_t opens;
};

struct note_link {
    uint16_t text, index; /* its copy, and its place in Apple's array */
    u32 first;
};

struct page_note {
    const void *of; /* compared only. NULL once Apple dropped the notes */
    u32 count, links, chosen;
    uint16_t title;
    struct note_link *link;
    char *copies;
    struct note_row rows[];
};

/* Apple's note. */

static int is_note_screen(void *controller)
{
    u32 screen = controller ? rvx_screen_id(controller) : 0;
    return screen == RES_Notes_Contents_Screen ||
           screen == RES_Notes_Contents_Screen_Alt;
}

static void *current_note(void)
{
    void *service = NATIVE_CALL(NotesService_Get)();
    return service ? NATIVE_CALL(NotesService_GetCurrentNote)(service) : NULL;
}

static const char *note_string(u32 property)
{
    void *service = apple_service(Service_Notes, Interface_Model);
    return service ? NATIVE_CALL(ResourceService_GetString)(service, property) : NULL;
}

static u32 links_of(const void *note)
{
    const void *all = RV_FIELD(note, Note_links, const void *);
    return all ? RV_FIELD(all, Array_count, u32) : 0;
}

static void *entry_at(const void *note, u32 index)
{
    void *all = RV_FIELD(note, Note_links, void *);
    void **entry =
        ((void **(*)(void *, u32))osos_method(all, Array_element_method))(all, index);
    return entry ? *entry : NULL;
}

/* Entry `index` when it is a link that can be chosen. The array also has the places links
 * lead to and links without a text, whose last character is before the first. */
static void *link_at(const void *note, u32 index)
{
    void *link = entry_at(note, index);
    return link && RV_FIELD(link, NoteLink_flags, u32) & NoteLinkFlags_Selectable &&
                   RV_FIELD(link, NoteLink_first_character, int32_t) <=
                       RV_FIELD(link, NoteLink_last_character, int32_t)
               ? link
               : NULL;
}

static const char *link_text(void *link)
{
    const char *text = NATIVE_CALL(NativeString_GetUtf8)(
        (struct NativeString *)((uint8_t *)link + NoteLink_text));
    return text ? text : "";
}

/* The copies. */

static u32 length_of(const char *text)
{
    u32 n = 0;
    while (text && text[n])
        n++;
    return n;
}

/* Cuts `text` into paragraphs at `rows` and `copies`, NULL to count them. `at` is where
 * the copies go on. */
static u32 split(const char *text, struct note_row *rows, char *copies, u32 *at)
{
    u32 count = 0, character = 0, to = *at;
    int open = 0;
    while (*text) {
        const char *line = text;
        int blank = 1;
        for (; *text && *text != '\n' && *text != '\r'; text++) {
            blank &= *text == ' ' || *text == '\t';
            character += ((uint8_t)*text & 0xc0) != 0x80;
        }
        const char *end = text;
        if (*text) {
            u32 both = text[0] == '\r' && text[1] == '\n' ? 2 : 1;
            text += both;
            character += both;
        }
        if (blank) {
            open = 0;
            continue;
        }
        if (!open)
            count++;
        if (rows) {
            if (open)
                copies[to - 1] = '\n';
            else
                rows[count - 1] = (struct note_row){.text = (uint16_t)to};
            while (line < end)
                copies[to++] = *line++;
            copies[to++] = 0;
            rows[count - 1].end = (uint16_t)character;
        }
        open = 1;
    }
    *at = to;
    return count;
}

/* A label is one line. */
static u32 copy_line(char *copies, u32 at, const char *text)
{
    while (text && *text) {
        copies[at++] = (uint8_t)*text < ' ' ? ' ' : *text;
        text++;
    }
    copies[at++] = 0;
    return at;
}

/* The paragraph with `character`, else the last one. */
static u32 row_with(const struct page_note *n, u32 character)
{
    u32 row = 0;
    while (row + 1 < n->count && n->rows[row].end <= character)
        row++;
    return row;
}

static void copy_links(struct page_note *n, const void *note, u32 at)
{
    for (u32 i = 0, all = links_of(note); i < all; i++) {
        void *link = link_at(note, i);
        if (!link)
            continue;
        u32 first = RV_FIELD(link, NoteLink_first_character, u32);
        n->link[n->links++] = (struct note_link){(uint16_t)at, (uint16_t)i, first};
        at = copy_line(n->copies, at, link_text(link));
        u32 last = row_with(n, RV_FIELD(link, NoteLink_last_character, u32));
        for (u32 row = row_with(n, first); n->count && row <= last; row++)
            n->rows[row].opens = 1;
    }
}

/* The copy of the current note, NULL without one, its text or memory. */
static struct page_note *read_note(void)
{
    /* The text brings the links. */
    void *note = current_note();
    const char *text = note ? note_string(NotesProperty_Text) : NULL,
               *title = text ? note_string(NotesProperty_Name) : NULL;
    if (!text)
        return NULL;
    u32 none = 0, links = 0, rows = split(text, NULL, NULL, &none);
    u32 bytes = length_of(title) + length_of(text) + 2;
    for (u32 i = 0, all = links_of(note); i < all; i++) {
        void *link = link_at(note, i);
        if (!link)
            continue;
        links++;
        bytes += length_of(link_text(link)) + 1;
    }
    /* Apple cuts a note at 4096 characters. */
    if (bytes > UINT16_MAX)
        return NULL;
    u32 fixed = sizeof(struct page_note) + rows * sizeof(struct note_row);
    fixed = (fixed + _Alignof(struct note_link) - 1) &
            ~(u32)(_Alignof(struct note_link) - 1);
    struct page_note *n =
        osos_import_alloc(fixed + links * sizeof(struct note_link) + bytes);
    if (!n)
        return NULL;
    *n = (struct page_note){.of = note, .count = rows};
    n->link = (struct note_link *)((uint8_t *)n + fixed);
    n->copies = (char *)(n->link + links);
    u32 at = copy_line(n->copies, 0, title);
    split(text, n->rows, n->copies, &at);
    copy_links(n, note, at);
    return n;
}

static struct page_note *ready; /* for the page that opens next */

int page_note_ready(void *controller)
{
    page_note_drop();
    if (is_note_screen(controller))
        ready = read_note();
    return ready || !is_note_screen(controller);
}

void page_note_drop(void)
{
    osos_import_free(ready);
    ready = NULL;
}

/* Half a second after a note opens or shows again, a timer of the service scrolls Apple's
 * text view to the place a link leads to. The service expects that view. No page has one,
 * so the timer stops while a page of a note is open. */

typedef int (*handler)(void *service, void *event);

static handler own_handler; /* the service's, while `hear` is in its place */
static u32 open_notes;

static handler *handler_slot(void)
{
    return (handler *)SITE_NotesService_HandleEvent_slot;
}

static void *anchor_timer(void *service)
{
    return (uint8_t *)service + NotesService_anchor_timer;
}

static PATCH_ARM int hear(void *service, void *event)
{
    /* Apple's own screen of a note can be above the page. */
    if (open_notes && RV_FIELD(event, Event_kind, u32) == Event_Timer &&
        RV_FIELD(event, TimerEventPayload_timer, void *) == anchor_timer(service) &&
        !is_note_screen(rvx_top_controller())) {
        NATIVE_CALL(Timer_Stop)(anchor_timer(service));
        return 0;
    }
    return own_handler(service, event);
}

static void begin_hearing(struct frame *f)
{
    if (f->drawn->note_open)
        return;
    f->drawn->note_open = 1;
    open_notes++;
    if (!own_handler) {
        own_handler = *handler_slot();
        *handler_slot() = hear;
    }
}

static void end_hearing(struct frame *f)
{
    if (!f->drawn->note_open)
        return;
    f->drawn->note_open = 0;
    if (--open_notes)
        return;
    void *service = NATIVE_CALL(NotesService_Get)();
    if (service && !is_note_screen(rvx_top_controller()))
        NATIVE_CALL(Timer_Stop)(anchor_timer(service));
    if (*handler_slot() == hear) {
        *handler_slot() = own_handler;
        own_handler = NULL;
    }
}

int page_notes_idle(void)
{
    return !own_handler && !ready;
}

/* The page. */

/* Goes to the place the last link leads to. 0 without one. */
static int go_to_place(struct frame *f, void *note)
{
    u32 character = RV_FIELD(note, Note_anchor_character, u32);
    RV_FIELD(note, Note_anchor_character, u32) = 0;
    if (!character || !f->drawn->note)
        return 0;
    f->selected = row_with(f->drawn->note, character - 1);
    f->drawn->page.scroll = -1;
    return 1;
}

int page_note_read(struct frame *f)
{
    struct rvx_page *p = f->drawn;
    if (!is_note_screen(f->stock_controller))
        return 0;
    begin_hearing(f);
    void *note = current_note();
    if (p->note && p->note->of == note) {
        if (note)
            RV_FIELD(note, Note_anchor_character, u32) = 0;
        return 1;
    }
    p->menu_count = 0;
    struct page_note *next = ready && ready->of == note ? ready : read_note();
    if (next == ready)
        ready = NULL;
    if (!next) {
        /* A USB session dropped the notes. The text stays, its links lead nowhere. */
        if (p->note) {
            p->note->of = NULL;
            p->note->links = 0;
            for (u32 i = 0; i < p->note->count; i++)
                p->note->rows[i].opens = 0;
        }
        return 1;
    }
    osos_import_free(p->note);
    p->note = next;
    f->selected = 0;
    p->page.scroll = 0;
    go_to_place(f, note);
    p->covered_row = f->selected;
    return 1;
}

void page_note_free(struct frame *f)
{
    osos_import_free(f->drawn->note);
    f->drawn->note = NULL;
    end_hearing(f);
}

const char *page_note_title(const struct frame *f)
{
    const struct page_note *n = f->drawn->note;
    return n ? n->copies : NULL;
}

u32 page_note_count(const struct frame *f)
{
    return f->drawn->note->count;
}

void page_note_row(const struct frame *f, u32 index, struct rv_page_row *out)
{
    const struct page_note *n = f->drawn->note;
    out->label = n->copies + n->rows[index].text;
    out->value = "";
    out->opens = n->rows[index].opens;
}

/* The links. */

void page_note_menu(struct frame *f)
{
    struct rvx_page *p = f->drawn;
    if (!p->note || !p->note->links)
        return;
    p->menu_count = (uint16_t)p->note->links;
    p->menu_selected = p->note->chosen;
    page_redraw(f);
}

const char *page_note_link(const struct frame *f, u32 index)
{
    const struct page_note *n = f->drawn->note;
    return n && index < n->links ? n->copies + n->link[index].text : "";
}

/* Apple's Select follows the first highlighted link. */
static int follow_link(struct frame *f, void *link)
{
    const void *note = f->drawn->note->of;
    for (u32 i = 0, all = links_of(note); i < all; i++) {
        void *other = entry_at(note, i);
        if (other)
            RV_FIELD(other, NoteLink_flags, u32) &= ~(u32)NoteLinkFlags_Highlighted;
    }
    RV_FIELD(link, NoteLink_flags, u32) |= NoteLinkFlags_Highlighted;
    return page_run_event(f->stock_controller, NULL, 1) == RV_OK;
}

void page_note_follow(struct frame *f, u32 chosen)
{
    struct page_note *n = f->drawn->note;
    void *note = current_note(), *controller = f->ctx.controller;
    if (!n || !note || n->of != note || chosen >= n->links)
        return;
    /* The service can have dropped the text with its links. */
    note_string(NotesProperty_Text);
    const struct note_link *l = n->link + chosen;
    void *link = l->index < links_of(note) ? link_at(note, l->index) : NULL;
    if (!link || RV_FIELD(link, NoteLink_first_character, u32) != l->first)
        return;
    n->chosen = chosen;
    apple_answer(f, follow_link, link);
    if (rvx_frame_of(controller) != f || rvx_top_controller() != controller)
        return;
    if (current_note() == note)
        go_to_place(f, note);
    page_redraw(f);
}
