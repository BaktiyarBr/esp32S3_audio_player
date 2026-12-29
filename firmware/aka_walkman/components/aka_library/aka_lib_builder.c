// Collects the tracks of a scan and writes them out as an index image.
#include <string.h>

#include "aka_lib_builder.h"
#include "esp_rom_crc.h"

#define NOT_FOUND UINT32_MAX
#define MAX_KINDS UINT16_MAX // genres, held in 16 bits in a track
#define FIXED_BYTES 4096     // the header, the index structure and its letter lists

static const char *text_at(const aka_lib_builder_t *builder, uint32_t offset)
{
    return (const char *)builder->pool.data + offset;
}

// Appends to the pool; NOT_FOUND without memory.
static uint32_t append(aka_lib_builder_t *builder, const char *text)
{
    const uint32_t offset = (uint32_t)builder->pool.used;
    const size_t bytes = strlen(text) + 1;
    char *end = aka_lib_vec_add(&builder->pool, bytes);
    if (end == NULL) {
        return NOT_FOUND;
    }
    memcpy(end, text, bytes);
    return offset;
}

typedef struct {
    const aka_lib_builder_t *builder;
    const char *text;
} text_key_t;

static bool same_text(const void *ctx, uint32_t offset)
{
    const text_key_t *key = ctx;
    return strcmp(text_at(key->builder, offset), key->text) == 0;
}

// The pool offset of `text`, stored once. NOT_FOUND without memory.
static uint32_t intern(aka_lib_builder_t *builder, const char *text)
{
    const text_key_t key = {.builder = builder, .text = text};
    const uint32_t hash = aka_lib_hash_text(AKA_LIB_HASH_SEED, text);
    uint32_t offset = 0;
    if (aka_lib_map_find(&builder->texts, hash, same_text, &key, &offset)) {
        return offset;
    }
    offset = append(builder, text);
    if (offset == NOT_FOUND || !aka_lib_map_put(&builder->texts, hash, offset)) {
        return NOT_FOUND;
    }
    return offset;
}

typedef struct {
    const aka_lib_table_t *table;
    uint32_t first;
    uint32_t second;
} row_key_t;

static bool same_row(const void *ctx, uint32_t index)
{
    const row_key_t *key = ctx;
    const aka_lib_row_t *row = aka_lib_table_rows(key->table) + index;
    return row->text == key->first && row->other == key->second;
}

// The index of the row (text, other) of a table, added if it is new.
static uint32_t row_of(aka_lib_table_t *table, uint32_t text, uint32_t other)
{
    const uint32_t pair[2] = {text, other};
    const uint32_t hash = aka_lib_hash(AKA_LIB_HASH_SEED, pair, sizeof(pair));
    const row_key_t key = {.table = table, .first = text, .second = other};
    uint32_t index = 0;
    if (aka_lib_map_find(&table->map, hash, same_row, &key, &index)) {
        return index;
    }
    index = aka_lib_table_count(table);
    aka_lib_row_t *row = aka_lib_vec_add(&table->rows, sizeof(*row));
    if (row == NULL) {
        return NOT_FOUND;
    }
    *row = (aka_lib_row_t){.text = text, .other = other};
    return aka_lib_map_put(&table->map, hash, index) ? index : NOT_FOUND;
}

static uint32_t add_folder(aka_lib_builder_t *builder, const char *path)
{
    const uint32_t text = intern(builder, path);
    return text == NOT_FOUND ? NOT_FOUND : row_of(&builder->folders, text, 0);
}

// The folder `path`. The root and every folder above it are added as well, so
// that it can be browsed to.
static uint32_t folder_of(aka_lib_builder_t *builder, const char *path)
{
    char prefix[AKA_LIBRARY_PATH_BYTES];
    if (strlen(path) >= sizeof(prefix) || add_folder(builder, "") == NOT_FOUND) {
        return NOT_FOUND;
    }
    strcpy(prefix, path);
    for (char *slash = strchr(prefix, '/'); slash != NULL; slash = strchr(slash + 1, '/')) {
        *slash = '\0';
        const uint32_t above = add_folder(builder, prefix);
        *slash = '/';
        if (above == NOT_FOUND) {
            return NOT_FOUND;
        }
    }
    return add_folder(builder, prefix);
}

aka_lib_builder_t *aka_lib_builder_new(void)
{
    aka_lib_builder_t *builder = aka_lib_alloc(sizeof(*builder));
    if (builder != NULL) {
        *builder = (aka_lib_builder_t){0};
    }
    return builder;
}

static void table_free(aka_lib_table_t *table)
{
    aka_lib_vec_free(&table->rows);
    aka_lib_map_free(&table->map);
}

void aka_lib_builder_free(aka_lib_builder_t *builder)
{
    if (builder == NULL) {
        return;
    }
    aka_lib_vec_free(&builder->pool);
    aka_lib_vec_free(&builder->tracks);
    aka_lib_map_free(&builder->texts);
    table_free(&builder->artists);
    table_free(&builder->albums);
    table_free(&builder->genres);
    table_free(&builder->folders);
    aka_lib_free(builder);
}

// What the loaded index will take, roughly and on the high side.
static size_t estimate(const aka_lib_builder_t *builder, const aka_lib_entry_t *entry)
{
    const size_t tracks = builder->tracks.used / sizeof(aka_lib_track_t) + 1;
    const size_t per_track = sizeof(aka_lib_track_t) + sizeof(uint32_t) // folder_order
                             + sizeof(aka_lib_search_t) + 1;
    const size_t names = (builder->albums.rows.used + builder->artists.rows.used) * 4;
    return FIXED_BYTES + tracks * per_track + builder->pool.used + names + builder->title_bytes
           + 2 * strlen(entry->title) + strlen(entry->file);
}

static esp_err_t fill(aka_lib_builder_t *builder, const aka_lib_entry_t *entry,
                      aka_lib_track_t *track)
{
    const uint32_t artist_text = intern(builder, entry->artist);
    const uint32_t album_text = intern(builder, entry->album);
    const uint32_t album_artist = intern(builder, entry->album_artist);
    const uint32_t genre_text = intern(builder, entry->genre);
    if (artist_text == NOT_FOUND || album_text == NOT_FOUND || album_artist == NOT_FOUND
        || genre_text == NOT_FOUND) {
        return ESP_ERR_NO_MEM;
    }
    *track = (aka_lib_track_t){
        .title = append(builder, entry->title),
        .file = append(builder, entry->file),
        .size = entry->size,
        .mtime = entry->mtime,
        .duration_ms = entry->duration_ms,
        .album = row_of(&builder->albums, album_text, album_artist),
        .artist = row_of(&builder->artists, artist_text, 0),
        .folder = folder_of(builder, entry->folder),
        .disc = entry->disc,
        .track = entry->track,
        .year = entry->year,
    };
    const uint32_t genre = row_of(&builder->genres, genre_text, 0);
    if (track->title == NOT_FOUND || track->file == NOT_FOUND || track->album == NOT_FOUND
        || track->artist == NOT_FOUND || track->folder == NOT_FOUND || genre >= MAX_KINDS) {
        return ESP_ERR_NO_MEM;
    }
    track->genre = (uint16_t)genre;
    return ESP_OK;
}

esp_err_t aka_lib_builder_add(aka_lib_builder_t *builder, const aka_lib_entry_t *entry)
{
    if (estimate(builder, entry) > AKA_LIB_BUDGET_BYTES) {
        return ESP_ERR_INVALID_SIZE;
    }
    aka_lib_track_t track;
    const esp_err_t err = fill(builder, entry, &track);
    if (err != ESP_OK) {
        return err;
    }
    aka_lib_track_t *slot = aka_lib_vec_add(&builder->tracks, sizeof(track));
    if (slot == NULL) {
        return ESP_ERR_NO_MEM;
    }
    *slot = track;
    builder->title_bytes += strlen(entry->title);
    return ESP_OK;
}

// ---- writing the image ----

static size_t image_size(const aka_lib_header_t *h)
{
    return sizeof(*h) + (size_t)h->track_count * sizeof(aka_lib_track_t)
           + (size_t)h->album_count * sizeof(aka_lib_album_t)
           + (size_t)h->artist_count * sizeof(aka_lib_name_t)
           + (size_t)h->genre_count * sizeof(aka_lib_name_t)
           + (size_t)h->folder_count * sizeof(aka_lib_folder_t)
           + (size_t)h->track_count * sizeof(uint32_t) + h->pool_bytes;
}

static aka_lib_header_t header_of(const aka_lib_builder_t *builder)
{
    aka_lib_header_t header = {
        .magic = AKA_LIB_MAGIC,
        .version = AKA_LIB_VERSION,
        .track_count = (uint32_t)(builder->tracks.used / sizeof(aka_lib_track_t)),
        .album_count = aka_lib_table_count(&builder->albums),
        .artist_count = aka_lib_table_count(&builder->artists),
        .genre_count = aka_lib_table_count(&builder->genres),
        .folder_count = aka_lib_table_count(&builder->folders),
        .pool_bytes = (uint32_t)builder->pool.used,
    };
    header.total_bytes = (uint32_t)image_size(&header);
    return header;
}

esp_err_t aka_lib_builder_finish(aka_lib_builder_t *builder, uint8_t **image, size_t *bytes)
{
    const aka_lib_header_t header = header_of(builder);
    uint8_t *data = aka_lib_alloc(header.total_bytes);
    if (data == NULL) {
        return ESP_ERR_NO_MEM;
    }
    memset(data, 0, header.total_bytes);
    memcpy(data, &header, sizeof(header));
    const esp_err_t err = aka_lib_builder_sections(builder, &header, data);
    if (err != ESP_OK) {
        aka_lib_free(data);
        return err;
    }
    const uint32_t crc = esp_rom_crc32_le(0, data + sizeof(header),
                                          header.total_bytes - (uint32_t)sizeof(header));
    memcpy(data + offsetof(aka_lib_header_t, crc32), &crc, sizeof(crc));
    *image = data;
    *bytes = header.total_bytes;
    return ESP_OK;
}
