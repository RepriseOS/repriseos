/* SPDX-License-Identifier: GPL-3.0-only */
/* Apple's notes as pages of text: the paragraphs, the links and the timer of the notes
 * service. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
/* The firmware's addresses fit 32 bits, the host's do not. */
#pragma GCC diagnostic ignored "-Wpragmas"
#pragma GCC diagnostic ignored "-Wunknown-warning-option"
#pragma GCC diagnostic ignored "-Wint-to-pointer-cast"
#pragma GCC diagnostic ignored "-Wint-to-void-pointer-cast"
#pragma GCC diagnostic ignored "-Wpointer-to-int-cast"
#pragma GCC diagnostic ignored "-Wvoid-pointer-to-int-cast"
#define _Static_assert(...)
#include "../../../core/apple/osos.h"
#include "../../../core/resident/patch.h"
#undef PATCH_ARM
#define PATCH_ARM
#include "../../../core/runtime/internal.h"
#include "../../../core/runtime/ui/screens.h"
#undef _Static_assert
#undef NATIVE_CALL
#define NATIVE_CALL(name) host_##name

/* The fields with a pointer sit where the host can align them. */
#undef Array_count
#define Array_count 0x8
#undef Note_links
#define Note_links 0x40
#undef NoteLink_text
#define NoteLink_text 0x20
#undef TimerEventPayload_timer
#define TimerEventPayload_timer 0x10

static uintptr_t slot;
#undef SITE_NotesService_HandleEvent_slot
#define SITE_NotesService_HandleEvent_slot &slot

static int no_memory, blocks;

static void *test_alloc(u32 bytes)
{
    if (no_memory)
        return NULL;
    blocks++;
    return calloc(1, bytes);
}

static void test_free(void *p)
{
    blocks -= p != NULL;
    free(p);
}

#define osos_import_alloc test_alloc
#define osos_import_free test_free

static void *host_NotesService_Get(void);
static void *host_NotesService_GetCurrentNote(void *service);
static const char *host_ResourceService_GetString(void *service, u32 property);
static const char *host_NativeString_GetUtf8(struct NativeString *s);
static void host_Timer_Stop(void *timer);

#include "../../../core/runtime/libraries/pages/notes.c"

enum { LINKS = 40 };

struct link {
    _Alignas(8) uint8_t fields[0x40];
};

struct note {
    _Alignas(8) uint8_t fields[0x80];

    struct {
        const uintptr_t *methods;
        u32 count[2];
    } array;

    struct link link[LINKS], *entry[LINKS];
    const char *title, *text;
};

static _Alignas(8) uint8_t service[NotesService_focus_timer + 0x40];
static struct note *current;
static void *top;
static int stops, passed, redraws;

static void *element(void *array, u32 i)
{
    struct note *n =
        (struct note *)((uint8_t *)array - __builtin_offsetof(struct note, array));
    return &n->entry[i];
}

static const uintptr_t array_methods[Array_element_method / 4 + 1] = {
    [Array_element_method / 4] = (uintptr_t)element};

static void make(struct note *n, const char *title, const char *text)
{
    memset(n, 0, sizeof *n);
    n->title = title;
    n->text = text;
    n->array.methods = array_methods;
    RV_FIELD(n, Note_links, void *) = &n->array;
}

static void add(struct note *n, u32 first, u32 last, u32 flags, const char *text)
{
    u32 *count = &RV_FIELD(&n->array, Array_count, u32), i = (*count)++;
    n->entry[i] = &n->link[i];
    RV_FIELD(&n->link[i], NoteLink_first_character, u32) = first;
    RV_FIELD(&n->link[i], NoteLink_last_character, u32) = last;
    RV_FIELD(&n->link[i], NoteLink_flags, u32) = flags;
    RV_FIELD(&n->link[i], NoteLink_text, const char *) = text;
}

static void *host_NotesService_Get(void)
{
    return service;
}

static void *host_NotesService_GetCurrentNote(void *s)
{
    assert(s == service);
    return current;
}

void *apple_service(u32 id, u32 interface)
{
    assert(id == Service_Notes && interface == Interface_Model);
    return service;
}

static const char *host_ResourceService_GetString(void *s, u32 property)
{
    assert(s == service && current);
    return property == NotesProperty_Text ? current->text : current->title;
}

static const char *host_NativeString_GetUtf8(struct NativeString *s)
{
    return *(const char **)s;
}

static void host_Timer_Stop(void *timer)
{
    assert(timer == service + NotesService_anchor_timer);
    stops++;
}

/* A controller is the number of its screen. */
u32 rvx_screen_id(void *controller)
{
    return *(u32 *)controller;
}

static struct frame *frames[2];

struct frame *rvx_frame_of(void *controller)
{
    for (int i = 0; i < 2; i++)
        if (frames[i] && frames[i]->ctx.controller == controller)
            return frames[i];
    return NULL;
}

void *rvx_top_controller(void)
{
    return top;
}

void page_redraw(struct frame *f)
{
    (void)f;
    redraws++;
}

int apple_answer(struct frame *f, int (*events)(struct frame *f, void *argument),
                 void *argument)
{
    int handled = events(f, argument);
    return handled;
}

static u32 contents = RES_Notes_Contents_Screen, other = RES_Notes_Instructions_Screen,
           canvas[2];
static u32 leads_to;
static struct note *opens_note;
static int runs, highlighted_link;

int page_run_event(void *controller, const char *name, int stand_in)
{
    (void)controller;
    assert(!name && stand_in);
    runs++;
    highlighted_link = -1;
    for (u32 i = 0; i < RV_FIELD(&current->array, Array_count, u32); i++)
        if (current->entry[i] &&
            RV_FIELD(current->entry[i], NoteLink_flags, u32) & 0x10) {
            assert(highlighted_link < 0);
            highlighted_link = (int)i;
        }
    if (opens_note) {
        current = opens_note;
        top = &other;
    }
    RV_FIELD(current, Note_anchor_character, u32) = leads_to;
    return RV_OK;
}

static int apples_handler(void *s, void *event)
{
    assert(s == service && event);
    passed++;
    return 5;
}

static int hears(u32 kind, void *timer)
{
    _Alignas(8) uint8_t event[0x20] = {0};
    RV_FIELD(event, Event_kind, u32) = kind;
    RV_FIELD(event, TimerEventPayload_timer, void *) = timer;
    return ((handler)slot)(service, event);
}

static const char *row_at(struct frame *f, u32 i)
{
    static char line[128];
    struct rv_page_row row = {.size = sizeof row};
    page_note_row(f, i, &row);
    assert(!*row.value);
    snprintf(line, sizeof line, "%s%s", row.label, row.opens ? " >" : "");
    return line;
}

static struct rvx_page drawn[2];
static struct frame page[2] = {
    {.stock_controller = &contents, .drawn = &drawn[0], .ctx.controller = &canvas[0]},
    {.stock_controller = &contents, .drawn = &drawn[1], .ctx.controller = &canvas[1]}};

static void open_note(int i, struct note *n)
{
    current = n;
    assert(page_note_ready(&contents) && !page_notes_idle());
    frames[i] = &page[i];
    top = &canvas[i];
    page[i].selected = 0;
    /* The page takes the copy that is there: it opens with its text without more memory. */
    int before = blocks;
    no_memory = 1;
    assert(page_note_read(&page[i]) && page[i].drawn->note && blocks == before);
    no_memory = 0;
}

static void close_note(int i)
{
    frames[i] = NULL;
    page_note_free(&page[i]);
    assert(!drawn[i].note && !drawn[i].note_open);
}

static struct note a, b;

static void test_paragraphs(void)
{
    struct frame *f = &page[0];
    /* Other screens of text are not the notes'. */
    assert(page_note_ready(&other));
    f->stock_controller = &other;
    assert(!page_note_read(f));
    f->stock_controller = &contents;

    make(&a, "A", "\n \nOne\ntwo\n\n\nThree \t\r\nfour\r\n \t\r\nfive\rsix\n");
    open_note(0, &a);
    assert(page_note_count(f) == 3 && !strcmp(page_note_title(f), "A"));
    assert(!strcmp(row_at(f, 0), "One\ntwo"));
    assert(!strcmp(row_at(f, 1), "Three \t\nfour"));
    assert(!strcmp(row_at(f, 2), "five\nsix"));
    page_note_menu(f);
    assert(!drawn[0].menu_count); /* no link */
    close_note(0);

    make(&a, "Empty", "");
    open_note(0, &a);
    assert(!page_note_count(f) && !strcmp(page_note_title(f), "Empty"));
    page_note_menu(f);
    assert(!drawn[0].menu_count);
    close_note(0);

    /* Without a note, its text or memory Apple's screen opens. */
    a.text = NULL;
    assert(!page_note_ready(&contents));
    a.text = "text";
    no_memory = 1;
    assert(!page_note_ready(&contents));
    no_memory = 0;
    static char longest[70000];
    memset(longest, 'x', sizeof longest - 1);
    a.text = longest;
    assert(!page_note_ready(&contents));
    longest[60000] = 0;
    open_note(0, &a);
    assert(strlen(drawn[0].note->copies + drawn[0].note->rows[0].text) == 60000);
    close_note(0);
    /* A page that did not open leaves nothing. */
    assert(page_note_ready(&contents) && page_note_ready(&contents) && blocks == 1);
    page_note_drop();
    assert(!blocks && page_notes_idle());
    /* Nor does a page of another note take the copy. */
    assert(page_note_ready(&contents));
    make(&b, "B", "other");
    current = &b;
    frames[0] = f;
    assert(page_note_read(f) && !strcmp(page_note_title(f), "B"));
    close_note(0);
    page_note_drop();
    current = NULL;
    assert(!page_note_ready(&contents) && !blocks);
}

static void test_links(void)
{
    struct frame *f = &page[0];
    struct rvx_page *p = &drawn[0];
    char title[] = "Notes", text[] = "\xc3\xa9\xe2\x82\xac see B\n\nplace\n\nsong\n";
    make(&a, title, text);
    add(&a, 3, 7, NoteLinkFlags_Selectable | 0x10, "see\nB");
    /* A place. Apple takes the first highlighted entry, also one without a text. */
    add(&a, 11, 10, NoteLinkFlags_Selectable | 0x10, "");
    add(&a, 12, 14, 2, "no link");
    add(&a, 17, 20, NoteLinkFlags_Selectable, "song");
    a.entry[4] = NULL;
    RV_FIELD(&a.array, Array_count, u32) = 5;
    open_note(0, &a);
    assert(page_note_count(f) == 3);
    assert(strstr(row_at(f, 0), " >") && !strcmp(row_at(f, 1), "place"));
    assert(!strcmp(row_at(f, 2), "song >"));
    /* The texts are copies. */
    memset(title, 'x', 5);
    memset(text, 'x', 9);
    assert(!strcmp(page_note_title(f), "Notes") && row_at(f, 0)[0] == '\xc3');

    page_note_menu(f);
    assert(p->menu_count == 2 && p->menu_selected == 0);
    assert(!strcmp(page_note_link(f, 0), "see B") &&
           !strcmp(page_note_link(f, 1), "song"));
    assert(!*page_note_link(f, 2));
    p->menu_count = 0;

    /* A song: the page stays where it is, and the menu opens on the link again. */
    f->selected = 1;
    page_note_follow(f, 1);
    assert(runs == 1 && highlighted_link == 3 && f->selected == 1 && !p->page.scroll);
    page_note_menu(f);
    assert(p->menu_selected == 1);
    p->menu_count = 0;

    /* A place in the same note, given as the character after it. */
    leads_to = 12;
    page_note_follow(f, 0);
    assert(highlighted_link == 0 && f->selected == 1 && p->page.scroll == -1);
    assert(!RV_FIELD(&a, Note_anchor_character, u32));
    p->page.scroll = 0;
    leads_to = 400;
    page_note_follow(f, 0);
    assert(f->selected == 2);

    /* Another note, at a place in it. The first page keeps its text. */
    make(&b, "B", "first\n\nsecond\n\nthird");
    RV_FIELD(&b, Note_anchor_character, u32) = 9;
    p->page.scroll = 40;
    f->selected = 0;
    open_note(1, &b);
    assert(page[1].selected == 1 && drawn[1].page.scroll == -1);
    assert(drawn[1].covered_row == 1);
    assert(!strcmp(page_note_title(f), "Notes") && page_note_count(f) == 3);
    /* A link of the page below cannot be chosen. */
    runs = 0;
    page_note_follow(f, 0);
    assert(!runs);

    /* Back: the page is as it was. */
    current = &a;
    close_note(1);
    top = &canvas[0];
    const char *kept = row_at(f, 0);
    assert(page_note_read(f) && p->page.scroll == 40 && !f->selected);
    assert(kept[0] == '\xc3' && p->note->links == 2);

    /* The chosen link opens another page above this one. */
    leads_to = 0;
    opens_note = &b;
    redraws = 0;
    page_note_follow(f, 0);
    assert(runs == 1 && !redraws);
    opens_note = NULL;
    current = &a;
    top = &canvas[0];
    f->selected = 0;

    /* The array can change behind the page. */
    runs = 0;
    RV_FIELD(&a.link[0], NoteLink_first_character, u32) = 4;
    page_note_follow(f, 0);
    RV_FIELD(&a.array, Array_count, u32) = 2;
    page_note_follow(f, 1);
    assert(!runs);

    /* A USB session takes the notes away. The text stays. */
    p->menu_count = 2;
    current = NULL;
    page_note_follow(f, 0);
    for (int i = 0; i < 2; i++) {
        assert(page_note_read(f) && page_note_count(f) == 3 && !p->menu_count);
        assert(!strcmp(row_at(f, 2), "song"));
    }
    page_note_menu(f);
    assert(!p->menu_count && !runs);
    close_note(0);
    assert(!blocks);
}

static void test_many_links(void)
{
    make(&a, "Many", "text\n\nmore");
    for (u32 i = 0; i < LINKS; i++)
        add(&a, 6, 6, NoteLinkFlags_Selectable, "m");
    open_note(0, &a);
    page_note_menu(&page[0]);
    assert(drawn[0].menu_count == LINKS);
    drawn[0].menu_count = 0;
    page_note_follow(&page[0], LINKS - 1);
    assert(highlighted_link == LINKS - 1);
    close_note(0);
}

static void test_timer(void)
{
    void *anchor = service + NotesService_anchor_timer,
         *focus = service + NotesService_focus_timer;
    assert(slot == (uintptr_t)apples_handler && page_notes_idle());
    make(&a, "A", "a");
    make(&b, "B", "b");
    open_note(0, &a);
    open_note(1, &b);
    assert(slot != (uintptr_t)apples_handler && !page_notes_idle());
    stops = passed = 0;
    hears(Event_Timer, anchor);
    assert(stops == 1 && !passed);
    assert(hears(Event_Timer, focus) == 5 && hears(Event_Notification, anchor) == 5);
    assert(stops == 1 && passed == 2);
    /* Apple's own screen of a note above the pages scrolls. */
    top = &contents;
    hears(Event_Timer, anchor);
    assert(stops == 1 && passed == 3);
    top = &canvas[1];

    close_note(1);
    page_note_free(&page[1]); /* once more does nothing */
    assert(slot != (uintptr_t)apples_handler && stops == 1);
    top = &other;
    close_note(0);
    assert(slot == (uintptr_t)apples_handler && page_notes_idle() && stops == 2);

    /* Another replacement on top stays, and events still reach Apple. */
    open_note(0, &a);
    uintptr_t ours = slot;
    slot = 1;
    close_note(0);
    assert(slot == 1 && !page_notes_idle());
    slot = ours;
    top = &canvas[0];
    passed = 0;
    hears(Event_Timer, anchor);
    assert(passed == 1);
    open_note(0, &a);
    close_note(0);
    assert(slot == (uintptr_t)apples_handler && page_notes_idle() && !blocks);
}

int main(void)
{
    slot = (uintptr_t)apples_handler;
    test_paragraphs();
    test_links();
    test_many_links();
    test_timer();
    puts("note pages passed");
    return 0;
}
