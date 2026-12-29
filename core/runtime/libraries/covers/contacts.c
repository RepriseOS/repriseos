/* SPDX-License-Identifier: GPL-3.0-only */

/* The photo of a contact (rv_contact_photo_get): a JPEG as Base64 text in the vCard file.
 *
 * The file task reads the text and checks the JPEG. The UI task decodes it, as Apple does
 * for the stock page: JpegDecoder_Decode has one state and no lock, and it waits for its
 * interrupt without a limit. */

#include "covers.h"
#include "runtime/libraries/contacts/model.h"
#include "osos.h"
#include "osos-2.0.5.h"
#include "rv_api.h"

enum {
    TEXT_MAX = 128 * 1024,
    WIDTH_MAX = 1024, /* a strip holds eight rows of it */
    DECODED_MAX = 2 * AREA_SIDE_MAX * AREA_SIDE_MAX,
    /* The rows the decoder writes past the last one at the size of the JPEG. */
    SPARE_ROWS = 32,
    /* More than the decoder's own blocks. It does not check that it got them. */
    DECODER_BYTES = 96 * 1024,
    CHROMA_GREY = 0x80, /* a grey JPEG leaves the chroma unwritten */
};

int cover_contacts_load(void)
{
    return contacts_load();
}

/* What names the picture: the contact's place in the list changes. 0 without one. */
static u32 id_of(const void *contact)
{
    u32 parts[] = {RV_FIELD(contact, Contact_vcard_file, u32),
                   RV_FIELD(contact, Contact_picture_offset, u32),
                   RV_FIELD(contact, Contact_picture_length, u32)};
    u32 id = 0x811c9dc5;
    if ((int32_t)parts[0] < 0 || !parts[2])
        return 0;
    for (u32 i = 0; i < sizeof parts / sizeof *parts; i++)
        id = (id ^ parts[i]) * 0x01000193;
    return id ? id : 1;
}

u32 cover_contact_id(u32 index)
{
    void *model = sorted_contacts();
    const void *contact =
        model && index < contact_count(model) ? contact_at(model, index) : NULL;
    return contact ? id_of(contact) : 0;
}

int cover_contact_find(u32 id, struct cover_job *job)
{
    void *model = contacts_load() ? NULL : NATIVE_CALL(ContactsModel_Get)(),
         *contact = NULL;
    for (u32 i = 0; model && !contact && i < contact_count(model); i++) {
        contact = contact_at(model, i);
        if (contact && id_of(contact) != id)
            contact = NULL;
    }
    if (!contact || !job)
        return contact != NULL;
    u32 string[NativeString_bytes / 4], length = 0;
    struct NativeString *path = (struct NativeString *)string;
    NATIVE_CALL(NativeString_InitEmpty)(path);
    int found =
        NATIVE_CALL(Contact_GetPictureLocation)(contact, path, &job->offset, &length);
    if (found)
        osos_path_init(&job->path, NATIVE_CALL(NativeString_GetUtf8)(path));
    NATIVE_CALL(NativeString_Destroy)(path);
    /* The loader counts no more than this. A longer text goes on in the file. */
    job->text_bytes = length < ContactsLoader_MaxValueCharacters ? length : TEXT_MAX;
    return found && length;
}

static int is_text(uint8_t c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
           c == '+' || c == '/';
}

static int is_space(uint8_t c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

/* The text without its line breaks, up to the first other character. Behind it can be
 * the name of the next line of the vCard, which decodes to bytes after the JPEG. */
static u32 read_text(void *file, struct cover_job *job)
{
    u32 kept = 0, got = 0;
    int more = 1;
    while (more && kept < job->text_bytes &&
           !osos_file_read(file, job->strip, COVER_STRIP_BYTES, &got) && got) {
        for (u32 i = 0; more && i < got && kept < job->text_bytes; i++) {
            if (is_text(job->strip[i]))
                job->text[kept++] = (char)job->strip[i];
            else
                more = is_space(job->strip[i]);
        }
        more = more && got == COVER_STRIP_BYTES;
    }
    return kept;
}

int cover_contact_load(struct cover_job *job)
{
    void *file;
    u32 kept = 0;
    if (osos_file_open_status(&job->path, 0, &file))
        return NOT_FOUND;
    if (!osos_file_seek(file, job->offset, 0))
        kept = read_text(file, job);
    osos_file_close(file);
    job->jpeg_bytes = kept ? NATIVE_CALL(Base64_DecodeInPlace)(job->text, kept) : 0;
    return cover_jpeg_check(job) ? OK : NOT_FOUND;
}

/* The size to decode at, in multiples of 8, with `side` for the shorter side. */
struct decoded {
    u32 side, width, height;
};

static int at_side(const struct cover_job *job, u32 side, struct decoded *d)
{
    u32 width = job->jpeg_width, height = job->jpeg_height,
        shorter = width < height ? width : height;
    d->side = side;
    d->width = (width * side / shorter) & ~7u;
    d->height = (height * side / shorter) & ~7u;
    if (d->width > WIDTH_MAX || d->width * d->height > DECODED_MAX)
        return 0;
    /* At an eighth the brightness is wrong. At its own size a JPEG that ends inside a
     * block gets a damaged edge. These are the scales the decoder goes by. */
    u32 across = width * 256 / d->width, down = height * 256 / d->height;
    return !(across == 0x800 && down == 0x800) &&
           !(across == 0x100 && down == 0x100 && ((width | height) & 15));
}

/* The decoder takes the nearest pixel, so a photo with enough of them is decoded at twice
 * the size, and area_row takes the average. `most` is the longest shorter side. */
static int choose(const struct cover_job *job, u32 most, struct decoded *d)
{
    u32 width = job->jpeg_width, height = job->jpeg_height;
    u32 side = width < height ? width : height, wanted = 2 * ((job->size + 7u) & ~7u);
    if (side > wanted)
        side = wanted;
    if (side > most)
        side = most;
    side &= ~7u;
    while (side && !at_side(job, side, d))
        side -= 8;
    return side != 0;
}

int cover_contact_decode(struct cover_job *job)
{
    struct decoded d;
    u32 most = AREA_SIDE_MAX, luma = 0, chroma = 0;
    uint8_t *y = NULL, quant[2][64];
    /* With less memory it gets coarser. */
    for (; !y && choose(job, most, &d); most = d.side / 2) {
        luma = d.width * (d.height + SPARE_ROWS);
        chroma = luma / 4;
        rvx_trim_bitmaps(luma + 2 * chroma + DECODER_BYTES);
        void *reserve = osos_import_alloc(DECODER_BYTES);
        y = reserve ? osos_import_alloc(luma + 2 * chroma) : NULL;
        if (reserve)
            osos_import_free(reserve);
    }
    if (!y)
        return NOT_FOUND;
    uint8_t *cb = y + luma, *cr = cb + chroma;
    for (u32 i = 0; i < 2 * chroma; i++)
        cb[i] = CHROMA_GREY;
    for (u32 i = 0; i < sizeof quant; i++)
        quant[i / 64][i % 64] = (uint8_t)job->text[job->quant[i / 64] + i % 64];
    cover_jpeg_swap_quants(quant);
    int e = NATIVE_CALL(JpegDecoder_Decode)(1, NULL, job->text, job->jpeg_bytes, y, cb,
                                            cr, d.width, d.height);
    cover_jpeg_swap_quants(quant);
    u32 left = (d.width - d.side) / 2, top = ((d.height - d.side) / 2) & ~1u,
        strip = COVER_STRIP_BYTES / (2 * d.width) & ~7u;
    area_init(&job->area, job->out, (job->size + 1u) & ~1u, d.side, job->size);
    for (u32 row = 0; !e && row < d.side; row += strip) {
        u32 rows = d.side - row < strip ? d.side - row : strip, from = top + row;
        uint16_t *pixels = (uint16_t *)(void *)job->strip;
        NATIVE_CALL(Yuv420_ToRgb565)((int)d.width, (int)rows, y + from * d.width,
                                     cb + from / 2 * (d.width / 2),
                                     cr + from / 2 * (d.width / 2), pixels);
        for (u32 i = 0; i < rows; i++)
            area_row(&job->area, pixels + i * d.width + left);
    }
    osos_import_free(y);
    return e ? NOT_FOUND : OK;
}
