/* SPDX-License-Identifier: GPL-3.0-only */
#include "store.h"
#include "preferences.h"

/* File words: magic, version, total bytes, FNV-1a of the record bytes, then records
 * of key, size and data padded to a word. Unknown records survive a rewrite, so
 * settings written by a newer build are kept by an older one. */
enum {
    MAGIC = 0x50574643, /* "CFWP" */
    VERSION = 1,
    HEADER = 4,
    CAPACITY = 128, /* words; the known records use well under half */
};

static const char file[] = "iPod_Control\\Device\\CFWPreferences";
static const char backup[] = "iPod_Control\\Device\\CFWPreferences.bak";
static uint32_t store[CAPACITY];
static int dirty, migrating, blocked;

static uint32_t words(uint32_t size)
{
    return (size + 3) / 4;
}

static uint32_t checksum(const uint32_t *record)
{
    const unsigned char *data = (const unsigned char *)record;
    uint32_t hash = 2166136261u;
    for (uint32_t i = HEADER * 4; i < record[2]; i++)
        hash = (hash ^ data[i]) * 16777619u;
    return hash;
}

/* Returns the word index of key's record, or the end of the records. */
static uint32_t find(uint32_t key)
{
    uint32_t i = HEADER, end = store[2] / 4;
    while (i < end && store[i] != key)
        i += 2 + words(store[i + 1]);
    return i;
}

static int valid(const uint32_t *record, uint32_t capacity)
{
    uint32_t end = record[2] / 4;
    if (record[0] != MAGIC || record[1] != VERSION || record[2] % 4 || end < HEADER ||
        end > capacity || record[3] != checksum(record))
        return 0;
    for (uint32_t i = HEADER; i < end; i += 2 + words(record[i + 1]))
        if (end - i < 2 || record[i + 1] > (end - i - 2) * 4)
            return 0;
    return 1;
}

static int read_store(const char *name, uint32_t *record, uint32_t capacity)
{
    int status = reprise_preferences_read_status(name, record, HEADER * 4);
    if (status != REPRISE_PREFERENCES_OK)
        return status;
    if (record[2] < HEADER * 4 || record[2] > capacity * 4)
        return REPRISE_PREFERENCES_SHORT;
    status = reprise_preferences_read_status(name, record, record[2]);
    return status == REPRISE_PREFERENCES_OK && !valid(record, capacity)
               ? REPRISE_PREFERENCES_SHORT
               : status;
}

int reprise_records_load(const char *primary, const char *bak, uint32_t *data,
                         uint32_t capacity)
{
    int first = read_store(primary, data, capacity);
    if (first == REPRISE_PREFERENCES_OK)
        return REPRISE_RECORDS_PRIMARY;
    int second = read_store(bak, data, capacity);
    int error =
        first == REPRISE_PREFERENCES_IO_ERROR || second == REPRISE_PREFERENCES_IO_ERROR;
    if (second == REPRISE_PREFERENCES_OK)
        return REPRISE_RECORDS_BACKUP | (error ? REPRISE_RECORDS_BLOCKED : 0);
    data[0] = MAGIC;
    data[1] = VERSION;
    data[2] = HEADER * 4;
    data[3] = checksum(data);
    return REPRISE_RECORDS_EMPTY | (error ? REPRISE_RECORDS_BLOCKED : 0);
}

void reprise_store_load(void)
{
    int status = reprise_records_load(file, backup, store, CAPACITY);
    dirty = status != REPRISE_RECORDS_PRIMARY;
    migrating = !!(status & REPRISE_RECORDS_EMPTY);
    blocked = !!(status & REPRISE_RECORDS_BLOCKED);
}

uint32_t reprise_store_get(uint32_t key, void *data, uint32_t capacity)
{
    uint32_t i = find(key);
    if (i >= store[2] / 4)
        return 0;
    uint32_t size = store[i + 1] < capacity ? store[i + 1] : capacity;
    const unsigned char *from = (const unsigned char *)&store[i + 2];
    for (uint32_t b = 0; b < size; b++)
        ((unsigned char *)data)[b] = from[b];
    return size;
}

void reprise_store_set(uint32_t key, const void *data, uint32_t size)
{
    if (size > (CAPACITY - HEADER - 2) * 4)
        return;
    const unsigned char *from = data;
    uint32_t i = find(key), end = store[2] / 4, need = 2 + words(size);
    if (i < end && store[i + 1] == size) {
        unsigned char *to = (unsigned char *)&store[i + 2];
        for (uint32_t b = 0; b < size; b++) {
            if (to[b] != from[b]) {
                to[b] = from[b];
                dirty = 1;
            }
        }
        return;
    }
    uint32_t old = i < end ? 2 + words(store[i + 1]) : 0;
    /* Capacity covers every known record; a record that cannot fit is not stored. */
    if (end - old + need > CAPACITY)
        return;
    for (uint32_t w = i + old; w < end; w++)
        store[w - old] = store[w];
    end -= old;
    store[end] = key;
    store[end + 1] = size;
    store[end + need - 1] = 0;
    unsigned char *to = (unsigned char *)&store[end + 2];
    for (uint32_t b = 0; b < size; b++)
        to[b] = from[b];
    store[2] = (end + need) * 4;
    dirty = 1;
}

void reprise_store_clear(void)
{
    if (store[2] > HEADER * 4)
        dirty = 1;
    store[2] = HEADER * 4;
}

int reprise_records_save(const char *primary, const char *bak, uint32_t *data,
                         uint32_t *previous, uint32_t capacity)
{
    int status = read_store(primary, previous, capacity);
    if (status == REPRISE_PREFERENCES_IO_ERROR)
        return 0;
    /* A torn primary leaves the backup intact until recovery succeeds. */
    if (status == REPRISE_PREFERENCES_OK &&
        !reprise_preferences_write(bak, previous, previous[2]))
        return 0;
    data[3] = checksum(data);
    return reprise_preferences_write(primary, data, data[2]);
}

int reprise_store_flush(void)
{
    if (!dirty)
        return 1;
    uint32_t previous[CAPACITY];
    if (blocked || !reprise_records_save(file, backup, store, previous, CAPACITY))
        return 0;
    dirty = migrating = 0;
    return 1;
}
