/* SPDX-License-Identifier: GPL-3.0-only */
/* The photo of a contact: where it lies, the text the file task reads, which JPEGs reach
 * the decoder, the size it decodes at and the picture. */
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#define _Static_assert(...)
#include "../../../core/runtime/libraries/covers/covers.h"
#include "../../../rvx-sdk/osos-2.0.5.h"
#include "../../../rvx-sdk/rv_api.h"
#undef _Static_assert
#undef NATIVE_CALL
#define NATIVE_CALL(name) native_##name
static uint8_t contacts_loading;
#undef ADDR_ContactsModel_Loading
#define ADDR_ContactsModel_Loading ((uintptr_t)&contacts_loading)
/* The standard tables, each entry with its place in the block. */
static u32 standard[2][64];
#undef ADDR_JpegStdLuminanceQuant
#undef ADDR_JpegStdChrominanceQuant
#define ADDR_JpegStdLuminanceQuant ((uintptr_t)standard[0])
#define ADDR_JpegStdChrominanceQuant ((uintptr_t)standard[1])
/* Apple's structs hold 32-bit pointers. Here a pointer takes twice its room. */
#undef RV_FIELD
#define RV_FIELD(base, offset, type)                                                   \
    (*(type *)(void *)((uint8_t *)(uintptr_t)(base) + 2 * (offset)))

static int blocks;
static u32 memory = ~0u; /* for one block */

static void *heap_alloc(u32 bytes)
{
    void *data = bytes > memory ? NULL : malloc(bytes);
    blocks += data != NULL;
    return data;
}

static void heap_free(void *data)
{
    blocks--;
    free(data);
}

#define osos_import_alloc(bytes) heap_alloc(bytes)
#define osos_import_free(data) heap_free(data)

int rvx_trim_bitmaps(u32 bytes)
{
    (void)bytes;
    return 0;
}

/* ---- The contacts ---- */

enum { PEOPLE = 3 };

static _Alignas(8) uint8_t model[1024], people[PEOPLE][2 * Contact_bytes + 8];
static int selected = -1, sorts;

static void *native_ContactsModel_Get(void)
{
    return model;
}

static void *native_ContactArray_Get(void *array, int index)
{
    assert(array == model + ContactsModel_contacts && index >= 0 && index < PEOPLE);
    return people[index];
}

static void native_ContactsModel_ApplySortPreference(void *m)
{
    assert(m == model);
    sorts++;
}

static void native_ContactsModel_Select(void *m, int index, int notify)
{
    assert(m == model && !notify);
    selected = index;
}

static int strings;

static struct NativeString *native_NativeString_InitEmpty(struct NativeString *s)
{
    strings++;
    return s;
}

static void native_NativeString_Destroy(struct NativeString *s)
{
    (void)s;
    strings--;
}

static const char *native_NativeString_GetUtf8(const struct NativeString *s)
{
    (void)s;
    return "Contacts/all.vcf";
}

static int native_Contact_GetPictureLocation(void *contact, struct NativeString *path,
                                             uint32_t *offset, uint32_t *length)
{
    (void)path;
    *offset = RV_FIELD(contact, Contact_picture_offset, u32);
    *length = RV_FIELD(contact, Contact_picture_length, u32);
    return (int)RV_FIELD(contact, Contact_vcard_file, u32) >= 0;
}

static void person(int index, u32 file, u32 offset, u32 length)
{
    RV_FIELD(people[index], Contact_vcard_file, u32) = file;
    RV_FIELD(people[index], Contact_picture_offset, u32) = offset;
    RV_FIELD(people[index], Contact_picture_length, u32) = length;
}

/* ---- The file ---- */

static char card[400 * 1024];
static u32 card_bytes, card_at;
static int opened, no_file;

#define osos_file_open_status(path, write, handle)                                      \
    (assert(!strcmp((path)->text, "Contacts/all.vcf") && !(write)), *(handle) = card,   \
     no_file ? 1 : (opened++, 0))
#define osos_file_close(file) ((void)(file), opened--)
#define osos_file_seek(file, offset, origin)                                           \
    ((void)(file), card_at = (u32)(offset), card_at > card_bytes)

static int file_read(void *file, void *data, u32 bytes, u32 *got)
{
    assert(file == card);
    *got = card_bytes - card_at < bytes ? card_bytes - card_at : bytes;
    memcpy(data, card + card_at, *got);
    card_at += *got;
    return 0;
}
#define osos_file_read(file, data, bytes, got) file_read(file, data, bytes, got)

static const char letters[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static uint32_t native_Base64_DecodeInPlace(char *text, uint32_t bytes)
{
    u32 bits = 0, have = 0, out = 0;
    for (u32 i = 0; i < bytes; i++) {
        const char *at = strchr(letters, text[i]);
        assert(at && text[i]);
        bits = bits << 6 | (u32)(at - letters);
        have += 6;
        if (have >= 8) {
            have -= 8;
            text[out++] = (char)(bits >> have);
        }
    }
    return out;
}

/* Lines of 76 characters behind a line break, as Apple's Contacts writes them. Returns
 * the characters without them. */
static u32 write_card(const uint8_t *data, u32 bytes, const char *after)
{
    u32 kept = 0;
    card_bytes = (u32)strlen(strcpy(card, "BEGIN:VCARD\r\nPHOTO;TYPE=JPEG;BASE64:"));
    u32 start = card_bytes;
    for (u32 i = 0; i < bytes; i += 3) {
        u32 three = (u32)data[i] << 16 | (i + 1 < bytes ? (u32)data[i + 1] << 8 : 0) |
                    (i + 2 < bytes ? data[i + 2] : 0);
        for (u32 k = 0; k < 4; k++) {
            if (i + k > bytes) {
                card[card_bytes++] = '=';
                continue;
            }
            if (kept % 76 == 0) {
                memcpy(card + card_bytes, "\r\n ", 3);
                card_bytes += 3;
            }
            card[card_bytes++] = letters[three >> (18 - 6 * k) & 63];
            kept++;
        }
    }
    strcpy(card + card_bytes, after);
    card_bytes += (u32)strlen(after);
    person(1, 0, start,
           kept < ContactsLoader_MaxValueCharacters ? kept
                                                    : ContactsLoader_MaxValueCharacters);
    return kept;
}

/* ---- The decoder: it paints each row in its number and marks the spare rows ---- */

static u32 width, height, decodes, given;
static int broken;
static u32 tables_seen[2]; /* the sum of each */
static uint8_t jpeg_seen[200 * 1024];

static int native_JpegDecoder_Decode(int memory, const char *path, const void *data,
                                     uint32_t bytes, uint8_t *y, uint8_t *cb,
                                     uint8_t *cr, uint32_t w, uint32_t h)
{
    assert(memory == 1 && !path && w && h && !(w % 8) && !(h % 8) && !opened);
    assert(!((uintptr_t)y & 3) && !((uintptr_t)cb & 3) && !((uintptr_t)cr & 3));
    memcpy(jpeg_seen, data, bytes);
    given = bytes;
    decodes++;
    width = w;
    height = h;
    for (u32 t = 0; t < 2; t++)
        for (u32 i = tables_seen[t] = 0; i < 64; i++)
            tables_seen[t] += standard[t][i] * (i + 1);
    for (u32 i = 0; i + 1 < bytes; i++)
        assert(jpeg_seen[i] != 0xff || jpeg_seen[i + 1] != 0xdb);
    for (u32 i = 0; i < w * (h + 32); i++)
        y[i] = i % w < 8 ? 200 : (uint8_t)(i / w);
    for (u32 i = 0; i < w / 2 * (h / 2 + 16); i++)
        assert(cb[i] == 0x80 && cr[i] == 0x80);
    cb[w / 2 * (h / 2 + 16) - 1] = cr[w / 2 * (h / 2 + 16) - 1] = 0;
    return broken;
}

/* The luma of the pixel. */
static void native_Yuv420_ToRgb565(int w, int h, const uint8_t *y, const uint8_t *cb,
                                   const uint8_t *cr, void *pixels)
{
    assert(w == (int)width && h > 0 && !(h & 1) && w * h * 2 <= COVER_STRIP_BYTES);
    assert(*cb == 0x80 && *cr == 0x80);
    for (int i = 0; i < w * h; i++)
        ((uint16_t *)pixels)[i] = y[i] >> 3;
}

#include "../../../core/runtime/libraries/covers/contacts.c"
#include "../../../core/runtime/libraries/covers/jpeg.c"

static struct cover_job job;
static uint16_t out[240 * 240];
static uint8_t jpeg[200 * 1024];
static u32 jpeg_bytes;

/* What `make` writes. A test changes one value and calls `plain` after it. */
static struct {
    u32 marker, parts, sampling, frames, scan_parts, scan_id, coder, spectral, interval;
    u32 quant_id, quant_use; /* of the chroma */
    u32 coders; /* tables of each kind */
    uint8_t counts[17], count_extra;
} form;

static void plain(void)
{
    memset(&form, 0, sizeof form);
    form.marker = 0xc0;
    form.parts = form.scan_parts = 3;
    form.sampling = 0x22;
    form.frames = form.coders = 1;
    form.spectral = 63;
    form.quant_id = form.quant_use = 1;
    form.counts[2] = 3;
}

static uint8_t *put;

static void segment(u32 marker, u32 bytes)
{
    *put++ = 0xff;
    *put++ = (uint8_t)marker;
    *put++ = (uint8_t)((bytes + 2) >> 8);
    *put++ = (uint8_t)(bytes + 2);
}

/* A JPEG of `bytes` bytes, or of its tables and two bytes more. */
static void make(u32 w, u32 h, u32 bytes)
{
    put = jpeg;
    memcpy(put, "\xff\xd8", 2);
    put += 2;
    segment(0xe0, 2);
    put += 2;
    segment(0xdb, 130);
    for (u32 t = 0; t < 2; t++) {
        *put++ = (uint8_t)(t ? form.quant_id : 0);
        for (u32 i = 0; i < 64; i++)
            *put++ = (uint8_t)(t ? 100 + i : 1 + i);
    }
    for (u32 n = 0; n < form.frames; n++) {
        segment(form.marker, 6 + 3 * form.parts);
        const uint8_t size[] = {8, (uint8_t)(h >> 8), (uint8_t)h, (uint8_t)(w >> 8),
                                (uint8_t)w, (uint8_t)form.parts};
        memcpy(put, size, sizeof size);
        put += sizeof size;
        for (u32 i = 0; i < form.parts; i++) {
            *put++ = (uint8_t)(i + 1);
            *put++ = (uint8_t)(i ? 0x11 : form.sampling);
            *put++ = (uint8_t)(i ? form.quant_use : 0);
        }
    }
    u32 values = 0;
    for (u32 i = 1; i <= 16; i++)
        values += form.counts[i];
    for (u32 c = 0; c < 2 * form.coders; c++) {
        segment(0xc4, 17 + values);
        *put++ = (uint8_t)((c & 1) << 4 | c >> 1);
        memcpy(put, form.counts + 1, 16);
        put += 16;
        for (u32 i = 0; i < values; i++)
            *put++ = (uint8_t)(form.count_extra + i % 12);
    }
    if (form.interval) {
        segment(0xdd, 2);
        *put++ = (uint8_t)(form.interval >> 8);
        *put++ = (uint8_t)form.interval;
    }
    segment(0xda, 4 + 2 * form.scan_parts);
    *put++ = (uint8_t)form.scan_parts;
    for (u32 i = 0; i < form.scan_parts; i++) {
        *put++ = (uint8_t)(i + 1 + form.scan_id);
        *put++ = (uint8_t)form.coder;
    }
    *put++ = 0;
    *put++ = (uint8_t)form.spectral;
    *put++ = 0;
    do
        *put++ = (uint8_t)(rand() % 255);
    while (put + 2 < jpeg + bytes);
    *put++ = 0xff;
    *put++ = 0xd9;
    jpeg_bytes = (u32)(put - jpeg);
}

static u32 id;

static int read_card(void)
{
    id = cover_contact_id(1);
    assert(id);
    memset(&job, 0xa5, sizeof job);
    job.text = NULL;
    assert(cover_contact_find(id, &job) && !strings);
    job.text = malloc(job.text_bytes);
    assert(job.text);
    int result = cover_contact_load(&job);
    assert(!opened);
    return result;
}

static int decode(u32 size)
{
    job.size = (uint16_t)size;
    job.out = out;
    memset(out, 0, sizeof out);
    int result = cover_contact_decode(&job);
    assert(!blocks);
    return result;
}

static int whole(u32 size, const char *after)
{
    write_card(jpeg, jpeg_bytes, after);
    int result = read_card();
    if (result == OK)
        result = decode(size);
    free(job.text);
    return result;
}

/* Whether the decoder got all of the JPEG, with its quantisation tables hidden. */
static int reached(void)
{
    return given == jpeg_bytes && jpeg[9] == 0xdb && jpeg_seen[9] == 0xe0 &&
           !memcmp(jpeg_seen, jpeg, 9) && !memcmp(jpeg_seen + 10, jpeg + 10, given - 10);
}

/* Whether a JPEG of `form` reaches the decoder. */
static int takes(u32 w, u32 h)
{
    u32 before = decodes;
    make(w, h, 0);
    int result = whole(40, "\r\nEND:VCARD\r\n");
    assert((result == OK) == (decodes == before + 1));
    plain();
    return result == OK;
}

#define WITH(field, value) (form.field = (value), 1)

/* The tables of the JPEG while it is decoded, the standard ones again after it. */
static void tables(u32 luma, u32 chroma)
{
    u32 sums[2] = {0, 0};
    for (u32 i = 0; i < 64; i++) {
        sums[0] += (luma + i) * (place[i] + 1u);
        sums[1] += (chroma + i) * (place[i] + 1u);
        assert(standard[0][i] == i && standard[1][i] == 100 + i);
    }
    assert(tables_seen[0] == sums[0] && tables_seen[1] == sums[1]);
}

int main(void)
{
    RV_FIELD(model, ContactsModel_contact_count, u32) = PEOPLE;
    for (u32 i = 0; i < 64; i++) {
        standard[0][i] = i;
        standard[1][i] = 100 + i;
    }
    plain();
    person(0, 0xffffffff, 0, 0);
    person(2, 0, 7, 0);

    /* Who has a photo. The id stays when the order changes. */
    make(100, 100, 900);
    write_card(jpeg, jpeg_bytes, "=\r\nEND:VCARD\r\n");
    id = cover_contact_id(1);
    assert(id && !cover_contact_id(0) && !cover_contact_id(2) && !cover_contact_id(3));
    memcpy(people[0], people[1], sizeof people[0]);
    person(1, 0xffffffff, 0, 0);
    assert(cover_contact_id(0) == id && cover_contact_find(id, NULL));
    assert(!cover_contact_find(id + 1, NULL));
    contacts_loading = 1;
    assert(cover_contacts_load() && !cover_contact_id(0) && !cover_contact_find(id, NULL));
    contacts_loading = 0;
    person(0, 0xffffffff, 0, 0);

    /* The text: with and without padding, before another line, and at the end of the
     * file. The decoder gets each byte of the JPEG. */
    static const char *const after[] = {"\r\nEND:VCARD\r\n", "\r\n\r\nTEL:1\r\n", "", "\r\n"};
    for (u32 i = 0; i < 12; i++) {
        make(100, 100, 900 + i % 3);
        assert(whole(40, after[i / 3]) == OK);
        assert(reached());
    }

    /* Longer than Apple's loader counts, up to the room. */
    make(320, 320, 60000);
    assert(whole(40, "\r\nEND:VCARD\r\n") == OK);
    assert(reached());
    make(320, 320, 120000);
    assert(whole(40, "\r\nEND:VCARD\r\n") == NOT_FOUND);

    /* A photo of nearly all shapes and sizes. */
    assert(takes(100, 100));
    tables(1, 100);
    assert(WITH(sampling, 0x21) && takes(100, 100));
    assert(WITH(sampling, 0x11) && takes(100, 100));
    assert(WITH(quant_use, 0) && takes(100, 100));
    tables(1, 1);
    assert(WITH(quant_id, 3) && WITH(quant_use, 3) && takes(100, 100));
    tables(1, 100);
    for (u32 sampling = 0x11; sampling <= 0x22; sampling += 0x11) {
        /* The decoder would go by the sampling of a grey one. */
        assert(WITH(parts, 1) && WITH(scan_parts, 1) && WITH(sampling, sampling));
        assert(takes(100, 100));
        tables(1, 1);
        u32 at = 2 + 6 + 4 + 130 + 4 + 7;
        assert(jpeg_seen[at] == 0x11 && jpeg[at] == sampling);
    }
    assert(takes(2000, 120) && width <= 1024 && height >= 40);
    assert(takes(1600, 1200) && takes(16, 16));

    /* None that the decoder cannot take or that would make it write past its tables. */
    assert(!takes(7, 100) && !takes(0, 0) && !takes(4097, 100) && !takes(33000, 5000));
    assert(!takes(65535, 65535) && !takes(2000, 1100) && !takes(3000, 16));
    assert(WITH(marker, 0xc1) && !takes(100, 100));
    assert(WITH(marker, 0xc2) && !takes(100, 100));
    assert(WITH(parts, 4) && WITH(scan_parts, 4) && !takes(100, 100));
    assert(WITH(parts, 2) && WITH(scan_parts, 2) && !takes(100, 100));
    assert(WITH(sampling, 0x12) && !takes(100, 100));
    assert(WITH(sampling, 0x41) && !takes(100, 100));
    assert(WITH(frames, 0) && !takes(100, 100));
    assert(WITH(frames, 2) && !takes(100, 100));
    assert(WITH(scan_parts, 1) && !takes(100, 100));
    assert(WITH(scan_parts, 120) && !takes(100, 100));
    assert(WITH(scan_id, 1) && !takes(100, 100));
    assert(WITH(coder, 0x01) && !takes(100, 100));
    assert(WITH(coder, 0x10) && !takes(100, 100));
    assert(WITH(coder, 0x40) && !takes(100, 100));
    assert(WITH(spectral, 5) && !takes(100, 100));
    assert(WITH(quant_use, 2) && !takes(100, 100));
    assert(WITH(quant_id, 4) && !takes(100, 100));
    assert(WITH(quant_id, 0x11) && !takes(100, 100));
    assert(WITH(count_extra, 9) && WITH(counts[2], 3) && takes(100, 100));
    assert(WITH(count_extra, 10) && !takes(100, 100));
    assert(WITH(counts[2], 4) && takes(100, 100));
    assert(WITH(counts[2], 2) && !takes(100, 100)); /* two free codes */
    assert(WITH(counts[2], 5) && !takes(100, 100)); /* more than there are */
    assert(WITH(counts[2], 0) && !takes(100, 100));
    assert(WITH(counts[2], 0) && WITH(counts[8], 255) && takes(100, 100));
    assert(WITH(counts[2], 2) && WITH(counts[8], 127) && takes(100, 100));
    /* The decoder has only the first 1,024 bytes of the headers. */
    assert(WITH(coders, 2) && WITH(counts[2], 0) && WITH(counts[8], 255));
    assert(!takes(100, 100));
    assert(WITH(coders, 4) && takes(100, 100));
    memset(form.counts, 0xff, sizeof form.counts);
    assert(!takes(100, 100));

    /* The restart markers: 49 blocks, one after 20 and one after 40. */
    for (u32 n = 0; n < 6; n++) {
        form.interval = n == 5 ? 0 : 20;
        make(100, 100, 2000);
        for (u32 i = 0; i < (n == 1 ? 1 : n == 2 ? 3 : 2); i++) {
            jpeg[1500 + 100 * i] = 0xff;
            jpeg[1501 + 100 * i] = (uint8_t)(0xd0 + (n == 3 ? 1 - i : i));
        }
        if (n == 4)
            jpeg[1501] = 0;
        assert((whole(40, "") == OK) == (n == 0));
    }
    plain();
    /* A coded 0xff is no marker. */
    make(100, 100, 2000);
    memcpy(jpeg + 1500, "\xff", 2);
    assert(whole(40, "") == OK);
    memcpy(jpeg + 1500, "\xff\xda", 2);
    assert(whole(40, "") == NOT_FOUND);

    make(100, 100, 900);
    u32 before = decodes;
    jpeg_bytes -= 2; /* cut */
    assert(whole(40, "") == NOT_FOUND && decodes == before);
    no_file = 1;
    make(100, 100, 900);
    assert(whole(40, "") == NOT_FOUND);
    no_file = 0;
    memory = 0;
    assert(whole(40, "") == NOT_FOUND);
    /* With less memory it is decoded smaller. */
    memory = ~0u;
    make(640, 640, 0);
    assert(whole(160, "") == OK && width == 320);
    memory = DECODER_BYTES + 1000;
    assert(whole(160, "") == OK && width == 160);
    memory = ~0u;
    broken = 1;
    assert(whole(40, "") == NOT_FOUND);
    broken = 0;

    /* Any bytes end without a read outside the buffer. */
    for (u32 n = 0; n < 20000; n++) {
        make(100, 100, 0);
        for (u32 k = 0; k < 1 + n % 4; k++)
            jpeg[(u32)rand() % jpeg_bytes] = (uint8_t)rand();
        if (n & 1)
            jpeg_bytes = 1 + (u32)rand() % jpeg_bytes;
        whole(40, "");
    }

    /* The size to decode at: twice the picture where the photo has it, never an eighth of
     * the photo, nor its own size when that ends inside a block. */
    for (u32 w = 8; w <= 700; w += 1 + (u32)rand() % 5)
        for (u32 k = 0; k < 6; k++) {
            u32 h = k < 2 ? w : 8 + (u32)rand() % 700, size = 1 + (u32)rand() % 240;
            u32 shorter = w < h ? w : h;
            make(w, h, 0);
            before = decodes;
            int result = whole(size, "");
            if (decodes == before) {
                assert(result == NOT_FOUND && (w >= 2 * h || h >= 2 * w || shorter < 16));
                continue;
            }
            assert(result == OK && (width < height ? width : height) >= 8);
            assert(width <= 1024 && height <= 1024);
            assert(!(width * 8 == w && height * 8 == h));
            assert(!(width == w && height == h && ((w | h) & 15)));
            u32 side = width < height ? width : height;
            assert(side <= shorter && side <= 320);
            assert(side + 16 >= shorter || side + 16 >= 320 || side + 8 >= 2 * size);
        }

    /* The square in the middle. */
    make(640, 320, 0);
    assert(whole(40, "") == OK && width == 160 && height == 80);
    assert(out[0] == 0 && out[39] == 0 && out[40 * 39] == 78 >> 3);
    make(320, 640, 0);
    assert(whole(41, "") == OK && width == 96 && height == 192);
    assert(out[1] == 200 >> 3 && out[42 * 20 + 20] == 96 >> 3);
    assert(!out[42 * 41 - 1] && out[42 * 40 + 39] == 142 >> 3);
    assert(sorts && selected == -1 && !strings);
    return 0;
}
